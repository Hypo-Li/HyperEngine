#include <Renderer/RenderPass/HZBPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/ViewState/SceneHistory.h>
#include <RenderBase/GpuResource/DefaultResources.h>

#include <HZBSeed.generated.h>
#include <HZBReduce.generated.h>

#include <algorithm>
#include <bit>

namespace hyp
{
    namespace
    {
        // HString::operator()(uint32_t) 是覆盖 mNumber 这一个槽位, 不是哈希合并(见
        // HString.cpp:209-214)——mip 必须跟原来一样烤进字面量本身, operator() 这一个数字槽位
        // 留给 viewId。mip0(baseExtent)尺寸封顶 kMaxHZBBaseExtentDim(8192px, 远超现实分辨率),
        // kMaxMipCount 是 floor(log2(8192))=13, 两者在 getMipCount() 里严格对应, 不是凑巧不越界
        constexpr uint32_t kMaxHZBBaseExtentDim = 8192u;
        constexpr uint32_t kMaxMipCount = 13u;
        const HString kMipNames[kMaxMipCount] = {
            "SceneHZBMip0"_hs, "SceneHZBMip1"_hs, "SceneHZBMip2"_hs, "SceneHZBMip3"_hs,
            "SceneHZBMip4"_hs, "SceneHZBMip5"_hs, "SceneHZBMip6"_hs, "SceneHZBMip7"_hs,
            "SceneHZBMip8"_hs, "SceneHZBMip9"_hs, "SceneHZBMip10"_hs, "SceneHZBMip11"_hs,
            "SceneHZBMip12"_hs,
        };

        HString mipTextureName(uint32_t mip, uint32_t viewId)
        {
            return kMipNames[mip](viewId);
        }

        uint2 mipExtent(uint2 baseExtent, uint32_t mip)
        {
            return uint2(
                std::max(baseExtent.x >> mip, 1u),
                std::max(baseExtent.y >> mip, 1u));
        }

        rhi::TextureViewDesc makeMipViewDesc(uint32_t mip)
        {
            rhi::TextureViewDesc desc;
            desc.type = rhi::TextureViewType::Texture_View_2D;
            desc.format = rhi::TextureFormat::RG32_SFLOAT;
            desc.range.aspect = rhi::TextureAspect::Color;
            desc.range.baseMip = mip;
            desc.range.mipCount = 1u;
            desc.range.baseLayer = 0u;
            desc.range.layerCount = 1u;
            return desc;
        }

        struct HZBBuildData
        {
            uint32_t viewId;
            uint32_t mipCount;
            uint2 baseExtent;
            bool persist;
            rg::TextureHandle sceneDepth;
            rg::TextureHandle mips[kMaxMipCount];
        };

        // SceneHistory 采用双缓冲乒乓写入，单槽位 BindGroupCache 每帧都会因 TextureView 切换而失效；
        // 按 2 槽位缓存可同时保留奇偶两帧的绑定，避免每帧重建描述符集。
        struct PingPongBindGroupCache
        {
            std::array<BindGroupCache<2>, 2> slots;
            uint32_t nextSlot = 0u;

            template <typename WriteFn>
            rhi::BindGroup* getOrUpdate(
                RenderBackend& renderBackend,
                const rhi::BindGroupLayout& layout,
                const rhi::TextureView* view0,
                const rhi::TextureView* view1,
                WriteFn&& writeCallback)
            {
                for (uint32_t i = 0u; i < 2u; ++i)
                {
                    if (!slots[i].needUpdate(view0, view1))
                    {
                        nextSlot = i ^ 1u;
                        return slots[i].getBindGroup();
                    }
                }
                auto& slot = slots[nextSlot];
                nextSlot ^= 1u;
                slot.update(renderBackend, layout, std::forward<WriteFn>(writeCallback));
                return slot.getBindGroup();
            }
        };

        struct HZBPassStorage
        {
            std::shared_ptr<PassShader> seedShader;
            TRefCountPtr<rhi::BindGroupLayout> seedLayout;
            TRefCountPtr<rhi::Pipeline> seedPipeline;
            std::vector<PingPongBindGroupCache> seedCaches;

            std::shared_ptr<PassShader> reduceShader;
            TRefCountPtr<rhi::BindGroupLayout> reduceLayout;
            TRefCountPtr<rhi::Pipeline> reducePipeline;
            std::vector<std::vector<PingPongBindGroupCache>> reduceCaches;
        };
    }

    void HZBPass::publishHistory(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view,
        SceneHistory& sceneHistory)
    {
        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        const uint2 sceneExtent(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w));
        const uint2 allocationExtent(std::max(sceneExtent.x, 1u), std::max(sceneExtent.y, 1u));
        const uint2 baseExtent(
            std::max(std::bit_ceil(allocationExtent.x) >> 1, 1u),
            std::max(std::bit_ceil(allocationExtent.y) >> 1, 1u));
        const uint32_t maxDim = std::min(std::max({ baseExtent.x, baseExtent.y, 1u }), kMaxHZBBaseExtentDim);
        const uint32_t mipCount = std::max(static_cast<uint32_t>(std::bit_width(maxDim)) - 1u, 1u);
        sceneHistory.ensureSceneHZBHistory(sceneExtent, baseExtent, mipCount);
        if (sceneExtent.x == 0u || sceneExtent.y == 0u)
            sceneHistory.ensureSceneHZBHistory(allocationExtent, baseExtent, mipCount);

        const bool valid = sceneExtent.x != 0u && sceneExtent.y != 0u && sceneHistory.isSceneHZBHistoryValid();
        rhi::TextureView* readView = valid ? &sceneHistory.getSceneHZBHistoryReadView()
            : &rendererContext.getRenderBackend().getDefaultResources().getBlackTextureView();
        auto& blackboard = renderGraph.getBlackboard();
        const HString readKey = valid ? "SceneHZBHistory"_hs(viewId) : "DefaultBlackTexture"_hs;
        rg::TextureHandle read = blackboard.get<rg::TextureHandle>(readKey);
        if (!read.isValid())
        {
            read = renderGraph.importTexture(readKey, readView, rhi::ResourceState::Shader_Sampled);
            blackboard.put(readKey, read);
        }
        blackboard.put("SceneHZBHistory"_hs(viewId), read);
        blackboard.put("SceneHZBHistoryValid"_hs(viewId), valid ? read : rg::TextureHandle{});

        const HString writeKey = "SceneHZBHistoryWrite"_hs(viewId);
        rg::TextureHandle write = blackboard.get<rg::TextureHandle>(writeKey);
        if (!write.isValid())
        {
            write = renderGraph.importTexture(writeKey, &sceneHistory.getSceneHZBHistoryWriteView(), rhi::ResourceState::Shader_Sampled);
            blackboard.put(writeKey, write);
        }
        blackboard.put(writeKey, write);
    }

    void HZBPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view,
        SceneHistory& sceneHistory)
    {
        rg::ScopedDebugGroup debugGroup(renderGraph, "HZB"_hs);
        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        const uint2 sceneExtent(
            static_cast<uint32_t>(viewport.z),
            static_cast<uint32_t>(viewport.w));
        const uint2 baseExtent(
            std::max(std::bit_ceil(sceneExtent.x) >> 1, 1u),
            std::max(std::bit_ceil(sceneExtent.y) >> 1, 1u));
        const uint32_t maxDim = std::min(std::max({ baseExtent.x, baseExtent.y, 1u }), kMaxHZBBaseExtentDim);
        const uint32_t numMips = std::max(static_cast<uint32_t>(std::bit_width(maxDim)) - 1u, 1u);
        const auto& blackboard = renderGraph.getBlackboard();
        const bool postNeeded = blackboard.get<rg::TextureHandle>("SceneHZBHistoryValid"_hs(viewId)).isValid()
            && blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)).isValid();
        const bool persist = !postNeeded || blackboard.get<rg::TextureHandle>("SceneHZB"_hs(viewId)).isValid();

        renderGraph.addComputePass<HZBBuildData>(
            "HZBBuild"_hs,
            [&](rg::RenderGraph::Builder& builder, HZBBuildData& data)
            {
                data.viewId = viewId;
                data.mipCount = numMips;
                data.baseExtent = baseExtent;
                data.persist = persist;
                data.sceneDepth = builder.sample(
                    builder.getBlackboard().get<rg::TextureHandle>("SceneDepthD"_hs(viewId)));

                rg::TextureHandle hzb;
                if (persist)
                {
                    hzb = builder.getBlackboard().get<rg::TextureHandle>("SceneHZBHistoryWrite"_hs(viewId));
                    builder.markSideEffect();
                }
                else
                {
                    rhi::TextureDesc desc;
                    desc.type = rhi::TextureType::Texture_2D;
                    desc.format = rhi::TextureFormat::RG32_SFLOAT;
                    desc.extent = { baseExtent.x, baseExtent.y, 1u };
                    desc.mipCount = numMips;
                    desc.layerCount = 1u;
                    desc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
                    hzb = builder.createTexture("SceneHZBPrePost"_hs(viewId), desc);
                }

                // 逐级子纹理只用来取视图, 不登记访问
                for (uint32_t mip = 0u; mip < numMips; ++mip)
                    data.mips[mip] = builder.createSubTexture(mipTextureName(mip, viewId), hzb, makeMipViewDesc(mip));

                hzb = builder.storage(hzb, rg::AccessType::Write_Only);
                if (persist)
                    builder.getBlackboard().put("SceneHZBHistoryWrite"_hs(viewId), hzb);
                builder.getBlackboard().put("SceneHZB"_hs(viewId), hzb);
            },
            [&rendererContext, &sceneHistory](rg::ExecuteContext& context, HZBBuildData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<HZBPass, HZBPassStorage>();
                auto& renderBackend = context.getRenderBackend();

                if (!storage.seedShader)
                {
                    storage.seedShader = std::make_shared<PassShader>(
                        renderBackend.getDevice(),
                        "HZBSeed",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(HZBSeed, Compute)));
                    storage.seedLayout = createPassBindGroupLayout(renderBackend, generated::kHZBSeed_Bindings);
                    storage.seedPipeline = createComputePipeline(
                        rendererContext, storage.seedShader->getVariant(), *storage.seedLayout);
                }
                if (!storage.reduceShader)
                {
                    storage.reduceShader = std::make_shared<PassShader>(
                        renderBackend.getDevice(),
                        "HZBReduce",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(HZBReduce, Compute)));
                    storage.reduceLayout = createPassBindGroupLayout(renderBackend, generated::kHZBReduce_Bindings);
                    storage.reducePipeline = createComputePipeline(
                        rendererContext, storage.reduceShader->getVariant(), *storage.reduceLayout);
                }

                if (storage.seedCaches.size() <= data.viewId)
                    storage.seedCaches.resize(data.viewId + 1u);
                if (storage.reduceCaches.size() <= data.viewId)
                    storage.reduceCaches.resize(data.viewId + 1u);
                auto& seedCache = storage.seedCaches[data.viewId];
                auto& reduceCaches = storage.reduceCaches[data.viewId];
                if (reduceCaches.size() < data.mipCount)
                    reduceCaches.resize(data.mipCount);

                auto& cmdList = context.getCommandList();
                rhi::TextureView* mip0 = context.getTexture(data.mips[0]);

                auto insertMipBarrier = [&](uint32_t baseMip, uint32_t mipCount, rhi::ResourceState oldState, rhi::ResourceState newState)
                {
                    rhi::TextureBarrier barrier;
                    barrier.texture = &mip0->getTexture();
                    barrier.range = mip0->getDesc().range;
                    barrier.range.baseMip = baseMip;
                    barrier.range.mipCount = mipCount;
                    barrier.oldState = oldState;
                    barrier.newState = newState;
                    cmdList.insertBarriers({}, { &barrier, 1 });
                };

                {
                    rhi::TextureView* sceneDepth = context.getTexture(data.sceneDepth);
                    rhi::BindGroup* seedBindGroup = seedCache.getOrUpdate(
                        renderBackend,
                        *storage.seedLayout,
                        sceneDepth,
                        mip0,
                        [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kHZBSeed_Bindings);
                            writer.setTexture("SceneDepth", sceneDepth);
                            writer.setTexture("SceneHZBMip0", mip0);
                            writer.apply(bindGroup);
                        });

                    const uint2 groupCount = dispatchGroupCountFor(data.baseExtent);
                    cmdList.beginComputePass();
                    cmdList.bindPipeline(storage.seedPipeline.get());
                    cmdList.setBindGroup(
                        2, rhi::PipelineBindPoint::Compute,
                        &storage.seedPipeline->getLayout(), seedBindGroup, {});
                    cmdList.dispatch(groupCount.x, groupCount.y, 1u);
                    cmdList.endComputePass();
                }

                for (uint32_t dstMip = 1u; dstMip < data.mipCount; ++dstMip)
                {
                    insertMipBarrier(dstMip - 1u, 1u, rhi::ResourceState::Compute_Shader_Storage_Write, rhi::ResourceState::Compute_Shader_Sampled);

                    rhi::TextureView* src = context.getTexture(data.mips[dstMip - 1u]);
                    rhi::TextureView* dst = context.getTexture(data.mips[dstMip]);
                    auto& cache = reduceCaches[dstMip];
                    rhi::BindGroup* reduceBindGroup = cache.getOrUpdate(
                        renderBackend,
                        *storage.reduceLayout,
                        src,
                        dst,
                        [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kHZBReduce_Bindings);
                            writer.setTexture("SrcHZBMip", src);
                            writer.setTexture("DstHZBMip", dst);
                            writer.apply(bindGroup);
                        });

                    const uint2 groupCount = dispatchGroupCountFor(mipExtent(data.baseExtent, dstMip));
                    cmdList.beginComputePass();
                    cmdList.bindPipeline(storage.reducePipeline.get());
                    cmdList.setBindGroup(
                        2, rhi::PipelineBindPoint::Compute,
                        &storage.reducePipeline->getLayout(), reduceBindGroup, {});
                    cmdList.dispatch(groupCount.x, groupCount.y, 1u);
                    cmdList.endComputePass();
                }

                if (data.mipCount > 1u)
                    insertMipBarrier(0u, data.mipCount - 1u, rhi::ResourceState::Compute_Shader_Sampled, rhi::ResourceState::Compute_Shader_Storage_Write);
                if (data.persist)
                    sceneHistory.swapSceneHZBHistory();
            },
            rg::PassFlags::Skip_Begin_Pass | rg::PassFlags::Skip_End_Pass);
    }
}
