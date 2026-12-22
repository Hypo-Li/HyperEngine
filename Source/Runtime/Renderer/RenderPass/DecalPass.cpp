#include <Renderer/RenderPass/DecalPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/Shader/RenderTagRegistry.h>

#include <array>
#include <memory>

namespace hyp
{
    namespace
    {
        struct DecalData
        {
            std::shared_ptr<DrawItemList> drawItems;
            std::shared_ptr<DrawBatchList> decalBatches;
            const SceneProxy* scene;
            uint32_t viewId;
            float4 viewport;
            rg::TextureHandle sceneColor;
            rg::TextureHandle gbufferA;
            rg::TextureHandle gbufferB;
            rg::TextureHandle gbufferC;
            rg::TextureHandle sceneDepthD;
            rg::TextureHandle sceneStencil;
        };

        struct DecalPassStorage
        {
            TRefCountPtr<rhi::BindGroupLayout> viewLayout;
            std::vector<BindGroupCache<3>> perViewCaches;
        };

        constexpr uint8_t kWriteMaskRGB = 0x7;

        TRefCountPtr<rhi::BindGroupLayout> createDecalViewLayout(BindGroupLayoutCache& cache)
        {
            std::vector<rhi::BindGroupLayoutEntry> entries(3);

            entries[0].binding = 0;
            entries[0].type = rhi::BindingType::Dynamic_Uniform_Buffer;
            entries[0].access = rhi::BindingAccess::Read_Only;
            entries[0].count = 1;
            entries[0].stageFlags = rhi::ShaderStage::All;

            entries[1].binding = 1;
            entries[1].type = rhi::BindingType::Sampled_Texture;
            entries[1].access = rhi::BindingAccess::Read_Only;
            entries[1].count = 1;
            entries[1].textureViewType = rhi::TextureViewType::Texture_View_2D;
            entries[1].textureSampleType = rhi::TextureSampleType::Depth;
            entries[1].stageFlags = rhi::ShaderStage::Fragment;

            entries[2].binding = 2;
            entries[2].type = rhi::BindingType::Sampled_Texture;
            entries[2].access = rhi::BindingAccess::Read_Only;
            entries[2].count = 1;
            entries[2].textureViewType = rhi::TextureViewType::Texture_View_2D;
            entries[2].textureSampleType = rhi::TextureSampleType::Uint;
            entries[2].stageFlags = rhi::ShaderStage::Fragment;

            return cache.getOrCreate(entries);
        }

        rhi::ColorBlendAttachmentState makeBlendAttachment(bool write, rhi::BlendFactor srcColor, rhi::BlendFactor dstColor)
        {
            rhi::ColorBlendAttachmentState state;
            state.blendEnable = write;
            state.srcColorBlendFactor = srcColor;
            state.dstColorBlendFactor = dstColor;
            state.colorBlendOp = rhi::BlendOp::Add;
            state.srcAlphaBlendFactor = rhi::BlendFactor::Zero;
            state.dstAlphaBlendFactor = rhi::BlendFactor::One;
            state.alphaBlendOp = rhi::BlendOp::Add;
            state.colorWriteMask = write ? kWriteMaskRGB : 0;
            return state;
        }

        class DecalColorBlendState : public ColorBlendState
        {
        public:
            DecalColorBlendState(DecalWriteFlags writeFlags, bool multiply)
            {
                mAttachments[0] = makeBlendAttachment(
                    enumHasAllFlags(writeFlags, DecalWriteFlags::Emissive),
                    rhi::BlendFactor::Src_Alpha, rhi::BlendFactor::One);
                mAttachments[1] = makeBlendAttachment(
                    enumHasAllFlags(writeFlags, DecalWriteFlags::Normal),
                    rhi::BlendFactor::Src_Alpha, rhi::BlendFactor::One_Minus_Src_Alpha);
                mAttachments[2] = makeBlendAttachment(
                    enumHasAllFlags(writeFlags, DecalWriteFlags::Metallic_Roughness_Specular),
                    rhi::BlendFactor::Src_Alpha, rhi::BlendFactor::One_Minus_Src_Alpha);
                mAttachments[3] = makeBlendAttachment(
                    enumHasAllFlags(writeFlags, DecalWriteFlags::Base_Color),
                    multiply ? rhi::BlendFactor::Dst_Color : rhi::BlendFactor::Src_Alpha,
                    rhi::BlendFactor::One_Minus_Src_Alpha);
            }

            virtual rhi::ColorBlendAttachmentState getAttachmentBlendState(uint8_t index) const noexcept override
            {
                return index < mAttachments.size() ? mAttachments[index] : kDefaultColorBlendAttachmentState;
            }

        private:
            std::array<rhi::ColorBlendAttachmentState, 4> mAttachments;
        };

        ColorBlendState* getDecalColorBlendState(DecalWriteFlags writeFlags, BlendMode blendMode)
        {
            static constexpr uint32_t kWriteFlagsCombinationCount = 16;
            static const std::array<std::unique_ptr<DecalColorBlendState>, kWriteFlagsCombinationCount * 2> states = []
            {
                std::array<std::unique_ptr<DecalColorBlendState>, kWriteFlagsCombinationCount * 2> result;
                for (uint32_t flags = 0; flags < kWriteFlagsCombinationCount; ++flags)
                {
                    result[flags * 2 + 0] = std::make_unique<DecalColorBlendState>(static_cast<DecalWriteFlags>(flags), false);
                    result[flags * 2 + 1] = std::make_unique<DecalColorBlendState>(static_cast<DecalWriteFlags>(flags), true);
                }
                return result;
            }();

            const uint32_t flagsIndex = static_cast<uint32_t>(writeFlags) & (kWriteFlagsCombinationCount - 1);
            const uint32_t multiplyIndex = blendMode == BlendMode::Multiply ? 1u : 0u;
            return states[flagsIndex * 2 + multiplyIndex].get();
        }
    }

    void DecalPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view,
        const RenderData& renderData
    )
    {
        renderGraph.addGraphicsPass<DecalData>(
            "Decal"_hs,
            [&](rg::RenderGraph::Builder& builder, DecalData& data)
            {
                data.drawItems = renderData.drawItems;
                data.decalBatches = renderData.decalBatches;
                data.scene = &scene;
                data.viewId = view.getViewId();
                data.viewport = view.getViewport();

                rg::Blackboard& blackboard = builder.getBlackboard();
                const uint32_t viewId = data.viewId;

                data.sceneColor = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("SceneColor"_hs(viewId)), rhi::AttachmentLoadOp::Load);
                data.gbufferA = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("GBufferA"_hs(viewId)), rhi::AttachmentLoadOp::Load);
                data.gbufferB = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("GBufferB"_hs(viewId)), rhi::AttachmentLoadOp::Load);
                data.gbufferC = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("GBufferC"_hs(viewId)), rhi::AttachmentLoadOp::Load);
                blackboard.put("SceneColor"_hs(viewId), data.sceneColor);
                blackboard.put("GBufferA"_hs(viewId), data.gbufferA);
                blackboard.put("GBufferB"_hs(viewId), data.gbufferB);
                blackboard.put("GBufferC"_hs(viewId), data.gbufferC);

                data.sceneDepthD = builder.sample(blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId)));
                data.sceneStencil = builder.sample(blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId)));
            },
            [&rendererContext](rg::ExecuteContext& context, DecalData& data)
            {
                if (data.decalBatches->batches.empty())
                {
                    context.beginPass();
                    return;
                }

                auto& storage = rendererContext.getPassStorage().getOrCreate<DecalPass, DecalPassStorage>();
                auto& renderBackend = context.getRenderBackend();

                if (!storage.viewLayout)
                {
                    storage.viewLayout = createDecalViewLayout(renderBackend.getBindGroupLayoutCache());
                }
                if (storage.perViewCaches.size() <= data.viewId)
                {
                    storage.perViewCaches.resize(data.viewId + 1);
                }
                auto& viewCache = storage.perViewCaches[data.viewId];

                const rhi::TextureView* sceneDepth = context.getTexture(data.sceneDepthD);
                const rhi::TextureView* sceneStencil = context.getTexture(data.sceneStencil);
                if (viewCache.needUpdate(&rendererContext.getViewDataManager().getViewDataBuffer(), sceneDepth, sceneStencil))
                {
                    viewCache.update(
                        renderBackend,
                        *storage.viewLayout,
                        [&](rhi::BindGroup& bindGroup)
                        {
                            rhi::BufferBindingInfo viewDataBinding{ &rendererContext.getViewDataManager().getViewDataBuffer(), 0, sizeof(ViewData) };

                            rhi::BindGroupEntry entries[3] = {};
                            entries[0] = { 0, rhi::BindingType::Dynamic_Uniform_Buffer, 0, { &viewDataBinding, 1 }, {}, {} };
                            entries[1] = { 1, rhi::BindingType::Sampled_Texture, 0, {}, { &sceneDepth, 1 }, {} };
                            entries[2] = { 2, rhi::BindingType::Sampled_Texture, 0, {}, { &sceneStencil, 1 }, {} };
                            bindGroup.update({ entries, 3 });
                        }
                    );
                }

                auto& cmdList = context.getCommandList();

                const std::vector<DrawBatch>& drawBatches = data.decalBatches->batches;
                const std::vector<uint32_t>& instanceIndices = data.decalBatches->instanceIndices;
                if (!rendererContext.getIndicesBuffer().upload(cmdList, instanceIndices))
                {
                    return;
                }

                const uint32_t viewDataDynamicOffset = rendererContext.getViewDataManager().getViewDataDynamicOffset(data.viewId);

                context.beginPass();

                setViewportAndScissor(cmdList, data.viewport);

                rhi::Pipeline* currentPipeline = nullptr;
                const rhi::PipelineLayout* instanceBindLayout = nullptr;
                const rhi::BindGroup* boundInstanceBindGroup = nullptr;
                MaterialProxy* prevMaterial = nullptr;
                for (const DrawBatch& drawBatch : drawBatches)
                {
                    const DrawItem& batchDrawItem = (*data.drawItems)[drawBatch.itemIndex];
                    MaterialProxy* batchMaterial = batchDrawItem.material;
                    VertexLayout vertexLayout = batchDrawItem.getVertexLayout();

                    rhi::Pipeline* pipeline = batchMaterial->getCachedPipeline(BuiltinRenderTags::Decal, vertexLayout);
                    if (!pipeline)
                    {
                        pipeline = createPipeline(rendererContext, *batchMaterial, vertexLayout, *storage.viewLayout);
                        batchMaterial->cachePipeline(BuiltinRenderTags::Decal, vertexLayout, pipeline);
                    }
                    if (pipeline != currentPipeline)
                    {
                        cmdList.bindPipeline(pipeline);
                        currentPipeline = pipeline;
                        cmdList.setBindGroup(
                            1,
                            rhi::PipelineBindPoint::Graphics,
                            &currentPipeline->getLayout(),
                            viewCache.getBindGroup(),
                            { &viewDataDynamicOffset, 1 }
                        );
                        prevMaterial = nullptr;
                    }

                    if (batchMaterial != prevMaterial)
                    {
                        const rhi::BindGroup* parametersBindGroup = batchMaterial->getParametersBindGroup();
                        if (parametersBindGroup)
                        {
                            cmdList.setBindGroup(
                                2,
                                rhi::PipelineBindPoint::Graphics,
                                &currentPipeline->getLayout(),
                                parametersBindGroup,
                                {}
                            );
                        }
                        prevMaterial = batchMaterial;
                    }

                    const rhi::BindGroup& instanceBindGroup = data.scene->getVertexLayoutBindGroup(vertexLayout.getType());
                    if (&currentPipeline->getLayout() != instanceBindLayout || &instanceBindGroup != boundInstanceBindGroup)
                    {
                        cmdList.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &currentPipeline->getLayout(), &instanceBindGroup, {});
                        instanceBindLayout = &currentPipeline->getLayout();
                        boundInstanceBindGroup = &instanceBindGroup;
                    }

                    batchDrawItem.draw(cmdList, drawBatch.instanceCount, drawBatch.firstInstance);
                }

                cmdList.setBindGroup(
                    1,
                    rhi::PipelineBindPoint::Graphics,
                    &rendererContext.getGlobalPipelineLayout(),
                    &rendererContext.getViewDataManager().getBindGroup(),
                    { &viewDataDynamicOffset, 1 }
                );

                context.endPass();
            },
            rg::PassFlags::Skip_Begin_Pass | rg::PassFlags::Skip_End_Pass
        );
    }

    rhi::Pipeline* DecalPass::createPipeline(
        RendererContext& rendererContext,
        MaterialProxy& material,
        VertexLayout vertexLayout,
        const rhi::BindGroupLayout& viewLayout
    )
    {
        auto shaderVariant = material.getOrCreateShaderVariant(BuiltinRenderTags::Decal, vertexLayout);
        auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();

        const rhi::BindGroup* materialParameterBindGroup = material.getParametersBindGroup();

        PipelineCache::PipelineLayoutKey layoutKey;
        layoutKey.bindGroupLayouts[0] = &rendererContext.getGlobalDataBindGroupLayout();
        layoutKey.bindGroupLayouts[1] = &viewLayout;
        layoutKey.bindGroupLayouts[2] = materialParameterBindGroup ? &materialParameterBindGroup->getLayout() : nullptr;
        layoutKey.bindGroupLayouts[3] = &rendererContext.getVertexLayoutBindGroupLayout(vertexLayout.getType());

        const MaterialProxy::Attributes attributes = material.getAttributes();

        GraphicsPipelineState pipelineState;
        pipelineState.topology = static_cast<uint32_t>(rhi::PrimitiveTopology::Triangle_List);
        pipelineState.samples = 0;
        pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::Front);
        pipelineState.frontFace = static_cast<uint32_t>(rhi::FrontFace::Counter_Clockwise);
        pipelineState.depthTestEnable = 0;
        pipelineState.depthWriteEnable = 0;
        pipelineState.depthCompareOp = static_cast<uint32_t>(rhi::CompareOp::Greater_Equal);
        pipelineState.stencilTestEnable = 0;
        pipelineState.stencilState = StencilState::get();
        pipelineState.colorBlendState = getDecalColorBlendState(attributes.decalWriteFlags, attributes.blendMode);
        pipelineState.shader = shaderVariant;
        pipelineState.vertexLayout = vertexLayout;
        pipelineState.attachmentFormats = AttachmentFormats::get<
            rhi::TextureFormat::Undefined,
            rhi::TextureFormat::RGBA16_SFLOAT,
            rhi::TextureFormat::RGB10A2_UNORM,
            rhi::TextureFormat::RGBA8_UNORM,
            rhi::TextureFormat::RGBA8_SRGB
        >();

        PipelineCache::GraphicsKey pipelineKey;
        pipelineKey.pipelineState = pipelineState;
        pipelineKey.pipelineLayout = pipelineCache.getOrCreateLayout(layoutKey);
        return pipelineCache.getOrCreateGraphicsPipeline(pipelineKey);
    }
}
