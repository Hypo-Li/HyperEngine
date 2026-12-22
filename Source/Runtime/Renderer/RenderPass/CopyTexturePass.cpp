#include <Renderer/RenderPass/CopyTexturePass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <CopyDepth.generated.h>
#include <CopyTexture.generated.h>
#include <CopyTextureCS_RGBA16F.generated.h>
#include <CopyTextureCS_RGBA8.generated.h>

#include <cassert>
#include <unordered_map>

namespace hyp
{
    namespace
    {
        struct CopyTransferData
        {
            rg::TextureHandle src;
            rg::TextureHandle dst;
        };

        struct CopyShaderData
        {
            uint32_t viewId;
            bool hasView;
            float4 viewport;
            rg::TextureHandle src;
            rg::TextureHandle dst;
        };

        struct PresentCopyData
        {
            uint32_t viewId;
            rg::TextureHandle src;
        };

        struct CopyTextureStorage
        {
            std::shared_ptr<PassShader> graphicsColorShader;
            TRefCountPtr<rhi::BindGroupLayout> graphicsColorLayout;
            std::unordered_map<uint32_t, TRefCountPtr<rhi::Pipeline>> graphicsColorPipelines;
            std::vector<BindGroupCache<1>> graphicsColorCaches;

            std::shared_ptr<PassShader> graphicsDepthShader;
            TRefCountPtr<rhi::BindGroupLayout> graphicsDepthLayout;
            std::unordered_map<uint64_t, TRefCountPtr<rhi::Pipeline>> graphicsDepthPipelines;
            std::vector<BindGroupCache<1>> graphicsDepthCaches;

            struct ComputeVariant
            {
                std::shared_ptr<PassShader> shader;
                TRefCountPtr<rhi::BindGroupLayout> layout;
                TRefCountPtr<rhi::Pipeline> pipeline;
                std::vector<BindGroupCache<2>> caches;
            };
            ComputeVariant computeRgba16f;
            ComputeVariant computeRgba8;
        };

        AttachmentFormats* getDepthAttachmentFormats(rhi::TextureFormat depthFormat)
        {
            switch (depthFormat)
            {
            case rhi::TextureFormat::D16_UNORM: return AttachmentFormats::get<rhi::TextureFormat::D16_UNORM>();
            case rhi::TextureFormat::D32_SFLOAT: return AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT>();
            case rhi::TextureFormat::D32_SFLOAT_S8_UINT: return AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT_S8_UINT>();
            default:
                assert(false && "Unsupported depth attachment format for CopyTexturePass");
                return nullptr;
            }
        }

        uint32_t sampleCountToLog2(uint32_t sampleCount)
        {
            uint32_t log2Samples = 0;
            while ((1u << log2Samples) < sampleCount)
            {
                ++log2Samples;
            }
            return log2Samples;
        }

        rhi::Pipeline* getOrCreateGraphicsColorPipeline(
            RendererContext& rendererContext,
            CopyTextureStorage& storage,
            rhi::TextureFormat dstFormat)
        {
            auto& backend = rendererContext.getRenderBackend();
            if (!storage.graphicsColorShader)
            {
                storage.graphicsColorShader = std::make_shared<PassShader>(
                    backend.getDevice(),
                    "CopyTexture",
                    makeVertexFragmentBytecode(
                        backend.getRHIBackend(),
                        GET_PASS_SHADER_BYTECODE(CopyTexture, Vertex),
                        GET_PASS_SHADER_BYTECODE(CopyTexture, Fragment)));
                storage.graphicsColorLayout = createPassBindGroupLayout(backend, generated::kCopyTexture_Bindings);
            }

            const uint32_t key = static_cast<uint32_t>(dstFormat);
            auto it = storage.graphicsColorPipelines.find(key);
            if (it != storage.graphicsColorPipelines.end())
                return it->second.get();

            GraphicsPipelineState state = createFullscreenPipelineState();
            state.shader = storage.graphicsColorShader->getVariant();
            state.attachmentFormats = getColorAttachmentFormats(dstFormat);
            TRefCountPtr<rhi::Pipeline> pipeline = createStandaloneGraphicsPipeline(
                rendererContext, state, *storage.graphicsColorLayout);
            rhi::Pipeline* result = pipeline.get();
            storage.graphicsColorPipelines.emplace(key, std::move(pipeline));
            return result;
        }

        rhi::Pipeline* getOrCreateGraphicsDepthPipeline(
            RendererContext& rendererContext,
            CopyTextureStorage& storage,
            rhi::TextureFormat dstFormat,
            uint32_t sampleCount)
        {
            auto& backend = rendererContext.getRenderBackend();
            if (!storage.graphicsDepthShader)
            {
                storage.graphicsDepthShader = std::make_shared<PassShader>(
                    backend.getDevice(),
                    "CopyDepth",
                    makeVertexFragmentBytecode(
                        backend.getRHIBackend(),
                        GET_PASS_SHADER_BYTECODE(CopyDepth, Vertex),
                        GET_PASS_SHADER_BYTECODE(CopyDepth, Fragment)));
                storage.graphicsDepthLayout = createPassBindGroupLayout(backend, generated::kCopyDepth_Bindings);
            }

            const uint32_t samplesLog2 = sampleCountToLog2(std::max(sampleCount, 1u));
            const uint64_t key = (static_cast<uint64_t>(dstFormat) << 8) | samplesLog2;
            auto it = storage.graphicsDepthPipelines.find(key);
            if (it != storage.graphicsDepthPipelines.end())
                return it->second.get();

            GraphicsPipelineState state = createFullscreenPipelineState();
            state.samples = samplesLog2;
            state.shader = storage.graphicsDepthShader->getVariant();
            state.depthTestEnable = 1;
            state.depthWriteEnable = 1;
            state.depthCompareOp = static_cast<uint32_t>(rhi::CompareOp::Always);
            state.attachmentFormats = getDepthAttachmentFormats(dstFormat);
            TRefCountPtr<rhi::Pipeline> pipeline = createStandaloneGraphicsPipeline(
                rendererContext, state, *storage.graphicsDepthLayout);
            rhi::Pipeline* result = pipeline.get();
            storage.graphicsDepthPipelines.emplace(key, std::move(pipeline));
            return result;
        }

        rhi::BindGroup* getOrUpdateSingleTextureBindGroup(
            RenderBackend& backend,
            std::vector<BindGroupCache<1>>& caches,
            uint32_t cacheIndex,
            const rhi::BindGroupLayout& layout,
            std::span<const rhi::PassShaderBindingDesc> bindings,
            const char* bindingName,
            const rhi::TextureView* srcView)
        {
            if (caches.size() <= cacheIndex)
                caches.resize(cacheIndex + 1);
            auto& cache = caches[cacheIndex];
            if (cache.needUpdate(srcView))
            {
                cache.update(backend, layout, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(bindings);
                    writer.setTexture(bindingName, srcView);
                    writer.apply(group);
                });
            }
            return cache.getBindGroup();
        }
    }

    rg::TextureHandle CopyTexturePass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const CopyTextureDesc& desc)
    {
        const uint32_t viewId = desc.view ? desc.view->getViewId() : 0u;
        const bool hasView = desc.view != nullptr;
        const float4 viewport = (desc.viewport.z > 0.0f && desc.viewport.w > 0.0f)
            ? desc.viewport
            : (desc.view ? desc.view->getViewport() : float4(0.0f));

        switch (desc.mode)
        {
        case CopyTextureMode::Transfer:
        {
            auto& pass = renderGraph.addTransferPass<CopyTransferData>(
                desc.passName,
                [&](rg::RenderGraph::Builder& builder, CopyTransferData& data)
                {
                    data.src = builder.transfer(desc.src, rg::AccessType::Read_Only);
                    data.dst = builder.transfer(desc.dst, rg::AccessType::Write_Only);
                },
                [](rg::ExecuteContext& context, CopyTransferData& data)
                {
                    const rhi::TextureView* srcView = context.getTexture(data.src);
                    rhi::TextureView* dstView = context.getTexture(data.dst);
                    const rhi::TextureDesc& srcDesc = srcView->getTexture().getDesc();
                    const rhi::TextureDesc& dstDesc = dstView->getTexture().getDesc();
                    assert(srcDesc.format == dstDesc.format && srcDesc.samples == dstDesc.samples);

                    rhi::TextureCopyRegion region{};
                    region.srcSlice = { srcView->getDesc().range.aspect, 0, 0, 1 };
                    region.dstSlice = { dstView->getDesc().range.aspect, 0, 0, 1 };
                    region.extent = {
                        std::min(srcDesc.extent.x, dstDesc.extent.x),
                        std::min(srcDesc.extent.y, dstDesc.extent.y),
                        1u
                    };
                    context.getCommandList().copyTexture(&srcView->getTexture(), &dstView->getTexture(), { &region, 1 });
                });
            return pass.getData().dst;
        }

        case CopyTextureMode::ComputeColor:
        {
            auto& pass = renderGraph.addComputePass<CopyShaderData>(
                desc.passName,
                [&](rg::RenderGraph::Builder& builder, CopyShaderData& data)
                {
                    data.viewId = viewId;
                    data.hasView = hasView;
                    data.viewport = viewport;
                    data.src = builder.sample(desc.src);
                    data.dst = builder.storage(desc.dst, rg::AccessType::Write_Only);
                },
                [&rendererContext](rg::ExecuteContext& context, CopyShaderData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<CopyTexturePass, CopyTextureStorage>();
                    auto& backend = context.getRenderBackend();
                    const rhi::TextureView* srcView = context.getTexture(data.src);
                    rhi::TextureView* dstView = context.getTexture(data.dst);
                    const rhi::TextureDesc& dstDesc = dstView->getTexture().getDesc();

                    const bool isRgba8 = dstDesc.format == rhi::TextureFormat::RGBA8_UNORM;
                    assert(isRgba8 || dstDesc.format == rhi::TextureFormat::RGBA16_SFLOAT);
                    auto& variant = isRgba8 ? storage.computeRgba8 : storage.computeRgba16f;
                    const auto bindings = isRgba8
                        ? std::span<const rhi::PassShaderBindingDesc>(generated::kCopyTextureCS_RGBA8_Bindings)
                        : std::span<const rhi::PassShaderBindingDesc>(generated::kCopyTextureCS_RGBA16F_Bindings);

                    if (!variant.pipeline)
                    {
                        auto bytecode = isRgba8
                            ? makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(CopyTextureCS_RGBA8, Compute))
                            : makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(CopyTextureCS_RGBA16F, Compute));
                        variant.shader = std::make_shared<PassShader>(backend.getDevice(), "CopyTextureCS", bytecode);
                        variant.layout = createPassBindGroupLayout(backend, bindings);
                        variant.pipeline = createStandaloneComputePipeline(rendererContext, variant.shader->getVariant(), *variant.layout);
                    }

                    if (variant.caches.size() <= data.viewId)
                        variant.caches.resize(data.viewId + 1);
                    auto& cache = variant.caches[data.viewId];
                    if (cache.needUpdate(srcView, dstView))
                    {
                        cache.update(backend, *variant.layout, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(bindings);
                            writer.setTexture("SourceTexture", srcView);
                            writer.setTexture("DestinationTexture", dstView);
                            writer.apply(group);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    ScopedGlobalBindGroupRestore restoreGlobal(
                        context, rendererContext, rhi::PipelineBindPoint::Compute,
                        data.hasView ? std::optional<uint32_t>(data.viewId) : std::nullopt);
                    cmdList.bindPipeline(variant.pipeline.get());
                    cmdList.setBindGroup(0, rhi::PipelineBindPoint::Compute, &variant.pipeline->getLayout(), cache.getBindGroup(), {});
                    const uint2 groupCount = dispatchGroupCountFor({ dstDesc.extent.x, dstDesc.extent.y });
                    cmdList.dispatch(groupCount.x, groupCount.y, 1u);
                });
            return pass.getData().dst;
        }

        case CopyTextureMode::GraphicsColor:
        {
            auto& pass = renderGraph.addGraphicsPass<CopyShaderData>(
                desc.passName,
                [&](rg::RenderGraph::Builder& builder, CopyShaderData& data)
                {
                    data.viewId = viewId;
                    data.hasView = hasView;
                    data.viewport = viewport;
                    data.src = builder.sample(desc.src);
                    data.dst = builder.addColorAttachment(desc.dst, desc.loadOp);
                },
                [&rendererContext](rg::ExecuteContext& context, CopyShaderData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<CopyTexturePass, CopyTextureStorage>();
                    auto& backend = context.getRenderBackend();
                    const rhi::TextureView* srcView = context.getTexture(data.src);
                    const rhi::TextureView* dstView = context.getTexture(data.dst);
                    const rhi::TextureDesc& dstDesc = dstView->getTexture().getDesc();

                    rhi::Pipeline* pipeline = getOrCreateGraphicsColorPipeline(rendererContext, storage, dstDesc.format);
                    rhi::BindGroup* bindGroup = getOrUpdateSingleTextureBindGroup(
                        backend, storage.graphicsColorCaches, data.viewId,
                        *storage.graphicsColorLayout, generated::kCopyTexture_Bindings, "SourceTexture", srcView);

                    const float4 targetViewport = (data.viewport.z > 0.0f && data.viewport.w > 0.0f)
                        ? data.viewport
                        : float4(0.0f, 0.0f, static_cast<float>(dstDesc.extent.x), static_cast<float>(dstDesc.extent.y));

                    auto& cmdList = context.getCommandList();
                    ScopedGlobalBindGroupRestore restoreGlobal(
                        context, rendererContext, rhi::PipelineBindPoint::Graphics,
                        data.hasView ? std::optional<uint32_t>(data.viewId) : std::nullopt);
                    setViewportAndScissor(cmdList, targetViewport);
                    cmdList.bindPipeline(pipeline);
                    cmdList.setBindGroup(0, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), bindGroup, {});
                    cmdList.draw(3, 1, 0, 0);
                });
            return pass.getData().dst;
        }

        case CopyTextureMode::GraphicsDepth:
        {
            auto& pass = renderGraph.addGraphicsPass<CopyShaderData>(
                desc.passName,
                [&](rg::RenderGraph::Builder& builder, CopyShaderData& data)
                {
                    data.viewId = viewId;
                    data.hasView = hasView;
                    data.viewport = viewport;
                    data.src = builder.sample(desc.src);
                    data.dst = builder.addDepthAttachment(desc.dst, desc.loadOp, true, 0.0f);
                },
                [&rendererContext](rg::ExecuteContext& context, CopyShaderData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<CopyTexturePass, CopyTextureStorage>();
                    auto& backend = context.getRenderBackend();
                    const rhi::TextureView* srcView = context.getTexture(data.src);
                    const rhi::TextureView* dstView = context.getTexture(data.dst);
                    const rhi::TextureDesc& dstDesc = dstView->getTexture().getDesc();

                    rhi::Pipeline* pipeline = getOrCreateGraphicsDepthPipeline(
                        rendererContext, storage, dstDesc.format, dstDesc.samples);
                    rhi::BindGroup* bindGroup = getOrUpdateSingleTextureBindGroup(
                        backend, storage.graphicsDepthCaches, data.viewId,
                        *storage.graphicsDepthLayout, generated::kCopyDepth_Bindings, "SourceDepthImage", srcView);

                    const float4 targetViewport = (data.viewport.z > 0.0f && data.viewport.w > 0.0f)
                        ? data.viewport
                        : float4(0.0f, 0.0f, static_cast<float>(dstDesc.extent.x), static_cast<float>(dstDesc.extent.y));

                    auto& cmdList = context.getCommandList();
                    ScopedGlobalBindGroupRestore restoreGlobal(
                        context, rendererContext, rhi::PipelineBindPoint::Graphics,
                        data.hasView ? std::optional<uint32_t>(data.viewId) : std::nullopt);
                    setViewportAndScissor(cmdList, targetViewport);
                    cmdList.bindPipeline(pipeline);
                    cmdList.setBindGroup(0, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), bindGroup, {});
                    cmdList.draw(3, 1, 0, 0);
                });
            return pass.getData().dst;
        }
        }

        assert(false && "Unhandled CopyTextureMode");
        return desc.dst;
    }

    void CopyTexturePass::addPresentToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        rg::TextureHandle src,
        const SceneView& view)
    {
        renderGraph.addPresentPass<PresentCopyData>(
            "Present"_hs,
            [&](rg::RenderGraph::Builder& builder, PresentCopyData& data)
            {
                data.viewId = view.getViewId();
                data.src = builder.sample(src);
            },
            [&rendererContext](rg::ExecuteContext& context, PresentCopyData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<CopyTexturePass, CopyTextureStorage>();
                auto& backend = context.getRenderBackend();
                const rhi::TextureView* srcView = context.getTexture(data.src);

                rhi::Pipeline* pipeline = getOrCreateGraphicsColorPipeline(
                    rendererContext, storage, context.getSwapchain().getSurfaceTextureFormat());
                rhi::BindGroup* bindGroup = getOrUpdateSingleTextureBindGroup(
                    backend, storage.graphicsColorCaches, data.viewId,
                    *storage.graphicsColorLayout, generated::kCopyTexture_Bindings, "SourceTexture", srcView);

                const uint2 swapchainExtent = context.getSwapchain().getExtent();
                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, float4(0.0f, 0.0f, static_cast<float>(swapchainExtent.x), static_cast<float>(swapchainExtent.y)));
                cmdList.bindPipeline(pipeline);
                cmdList.setBindGroup(0, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), bindGroup, {});
                cmdList.draw(3, 1, 0, 0);
            });
    }
}
