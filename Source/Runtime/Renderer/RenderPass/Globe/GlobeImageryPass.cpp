#include <Renderer/RenderPass/Globe/GlobeImageryPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <GlobeImageryMip.generated.h>
#include <GlobeImageryReproject.generated.h>
#include <GlobeElevationMip.generated.h>
#include <GlobeElevationReproject.generated.h>

#include <algorithm>
#include <array>
#include <bit>
#include <span>

// ============================ Globe 的 GPU 计算 pass ============================
// 本文件把 GlobeManager 在 prepare 里上传好的瓦片, 在 render graph 里做后续加工。影像和高程共用同一套逻辑(用 LayerKind 区分)。
// 对每个图层依次(没有对应工作的步骤会被跳过):
//   ① 源数组 mip: 墨卡托数据新到的源瓦片, 先为变化的层逐级生成 mip(重投影时按需选 mip 采样, 避免走样);
//   ② 重投影: 把墨卡托源瓦片按任务重采样成等经纬度的目标瓦片, 写进目标数组(Shader/Globe/*Reproject.slang);
//   ③ 目标数组 mip: 为变化的目标层生成 mip, 只有影像需要(高程只有 1 级)。
// 经纬度数据没有源数组和重投影, 只有目标数组的 mip(影像)。绘制地球的 pass 之后采样这些数组。
namespace hyp
{
    namespace
    {
        // 影像源数组的 mip 数, 高程源数组的更少
        constexpr uint32_t kMaxMipCount = std::bit_width(kGlobeImageryTileSize);

        // 影像和高程各有一套着色器和管线, 其余流程相同
        using LayerKind = GlobeLayerKind;

        // 每一级 mip 的绑定组缓存(每级的输入输出视图不同); 资源没变时复用, 避免每帧重建
        using MipBindGroupCaches = std::array<BindGroupCache<3>, kMaxMipCount>;

        // 一种图层(影像或高程)的着色器和管线, 懒创建后跨帧保存在 pass 存储里
        struct KindStorage
        {
            std::shared_ptr<PassShader> mipShader;
            TRefCountPtr<rhi::BindGroupLayout> mipLayout;
            TRefCountPtr<rhi::Pipeline> mipPipeline;

            std::shared_ptr<PassShader> reprojectShader;
            TRefCountPtr<rhi::BindGroupLayout> reprojectLayout;
            TRefCountPtr<rhi::Pipeline> reprojectPipeline;
        };

        // 一个图层的绑定组缓存。同一帧里多个图层的 pass 各自录制命令, 它们的绑定组内容不同,
        // 所以缓存不能在图层之间共用, 否则后录的 pass 会改写先录的 pass 要用的绑定组
        struct LayerCaches
        {
            MipBindGroupCaches targetMipCaches;
            MipBindGroupCaches sourceMipCaches;
            BindGroupCache<4> reprojectCache;
        };

        // 影像的第 0 到 3 张用 0 到 3, 高程用 kMaxGlobeImageryLayers
        constexpr uint32_t kElevationLayerIndex = kMaxGlobeImageryLayers;

        struct GlobeImageryPassStorage
        {
            std::array<KindStorage, 2> kinds;
            std::array<LayerCaches, kMaxGlobeImageryLayers + 1> layers;
        };

        struct MipChainPassData
        {
            LayerKind kind;
            uint32_t layerIndex;
            rhi::Buffer* dirtySlotBuffer;
            uint32_t dirtySlotCount;
            bool isSource;
            uint32_t mipCount;
            uint32_t tileSize;
            std::array<rg::TextureHandle, kMaxMipCount> mips;
        };

        struct ReprojectPassData
        {
            LayerKind kind;
            uint32_t layerIndex;
            uint32_t tileSize;
            rhi::Buffer* jobBuffer;
            rhi::Sampler* sampler;
            uint32_t jobCount;
            rg::TextureHandle source;
            rg::TextureHandle target;
        };

        rhi::TextureFormat getLayerFormat(LayerKind kind)
        {
            return kind == LayerKind::Imagery ? rhi::TextureFormat::RGBA8_UNORM : rhi::TextureFormat::R32_SFLOAT;
        }

        std::span<const rhi::PassShaderBindingDesc> getMipBindings(LayerKind kind)
        {
            return kind == LayerKind::Imagery
                ? std::span<const rhi::PassShaderBindingDesc>(generated::kGlobeImageryMip_Bindings)
                : std::span<const rhi::PassShaderBindingDesc>(generated::kGlobeElevationMip_Bindings);
        }

        std::span<const rhi::PassShaderBindingDesc> getReprojectBindings(LayerKind kind)
        {
            return kind == LayerKind::Imagery
                ? std::span<const rhi::PassShaderBindingDesc>(generated::kGlobeImageryReproject_Bindings)
                : std::span<const rhi::PassShaderBindingDesc>(generated::kGlobeElevationReproject_Bindings);
        }

        rhi::TextureViewDesc makeMipViewDesc(uint32_t mip, uint32_t layerCount, LayerKind kind)
        {
            rhi::TextureViewDesc desc;
            desc.type = rhi::TextureViewType::Texture_View_2D_Array;
            desc.format = getLayerFormat(kind);
            desc.range.aspect = rhi::TextureAspect::Color;
            desc.range.baseMip = mip;
            desc.range.mipCount = 1;
            desc.range.baseLayer = 0;
            desc.range.layerCount = layerCount;
            return desc;
        }

        void ensureMipPipeline(RendererContext& rendererContext, RenderBackend& renderBackend, LayerKind kind, KindStorage& storage)
        {
            if (storage.mipShader)
                return;

            if (kind == LayerKind::Imagery)
            {
                storage.mipShader = std::make_shared<PassShader>(
                    renderBackend.getDevice(),
                    "GlobeImageryMip",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(GlobeImageryMip, Compute)));
            }
            else
            {
                storage.mipShader = std::make_shared<PassShader>(
                    renderBackend.getDevice(),
                    "GlobeElevationMip",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(GlobeElevationMip, Compute)));
            }
            storage.mipLayout = createPassBindGroupLayout(renderBackend, getMipBindings(kind));
            storage.mipPipeline = createStandaloneComputePipeline(rendererContext, storage.mipShader->getVariant(), *storage.mipLayout);
        }

        void ensureReprojectPipeline(RendererContext& rendererContext, RenderBackend& renderBackend, LayerKind kind, KindStorage& storage)
        {
            if (storage.reprojectShader)
                return;

            if (kind == LayerKind::Imagery)
            {
                storage.reprojectShader = std::make_shared<PassShader>(
                    renderBackend.getDevice(),
                    "GlobeImageryReproject",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(GlobeImageryReproject, Compute)));
            }
            else
            {
                storage.reprojectShader = std::make_shared<PassShader>(
                    renderBackend.getDevice(),
                    "GlobeElevationReproject",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(GlobeElevationReproject, Compute)));
            }
            storage.reprojectLayout = createPassBindGroupLayout(renderBackend, getReprojectBindings(kind));
            storage.reprojectPipeline = createStandaloneComputePipeline(
                rendererContext, storage.reprojectShader->getVariant(), *storage.reprojectLayout);
        }

        // 给纹理数组里"变化的层"生成 mip 链: 对每个目标 mip 级(从 1 开始), 先把上一级切成可采样状态, 然后派发一次计算:
        // 线程组覆盖该级的宽高, z 方向的组数就是变化的层数(着色器按层号缓冲找到具体是哪几层)。
        // 一个 mip 的计算要读上一个 mip 的结果, 所以每级之间用屏障隔开, 并且每级单独开始和结束 pass(Skip_Begin_Pass / Skip_End_Pass)。
        // 结束时再把所有 mip 还原成 render graph 认为的"整张纹理处于写入"状态。
        rg::TextureHandle addMipChainPass(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            rg::TextureHandle texture,
            GlobeTextureArray& array,
            LayerKind kind,
            uint32_t layerIndex,
            bool isSource)
        {
            const bool isImagery = kind == LayerKind::Imagery;
            const HString viewName = isSource
                ? (isImagery ? "GlobeSourceMipView"_hs : "GlobeElevationSourceMipView"_hs)
                : "GlobeImageryMipView"_hs;
            const HString passName = isSource
                ? (isImagery ? "GlobeSourceMip"_hs : "GlobeElevationSourceMip"_hs)
                : "GlobeImageryMip"_hs;
            const uint32_t layerCount = array.slotCount;

            renderGraph.addComputePass<MipChainPassData>(
                passName,
                [&](rg::RenderGraph::Builder& builder, MipChainPassData& data)
                {
                    builder.markSideEffect();

                    data.kind = kind;
                    data.layerIndex = layerIndex;
                    data.dirtySlotBuffer = array.dirtySlotBuffer.get();
                    data.dirtySlotCount = static_cast<uint32_t>(array.dirtySlots.size());
                    data.isSource = isSource;
                    data.mipCount = array.mipCount;
                    data.tileSize = array.tileSize;

                    // 逐级子纹理只用来取视图, 不登记访问
                    for (uint32_t mip = 0; mip < array.mipCount; ++mip)
                        data.mips[mip] = builder.createSubTexture(viewName(mip), texture, makeMipViewDesc(mip, layerCount, kind));

                    texture = builder.storage(texture, rg::AccessType::Write_Only);
                },
                [&rendererContext](rg::ExecuteContext& context, MipChainPassData& data)
                {
                    auto& passStorage = rendererContext.getPassStorage().getOrCreate<GlobeImageryPass, GlobeImageryPassStorage>();
                    KindStorage& storage = passStorage.kinds[static_cast<uint32_t>(data.kind)];
                    LayerCaches& layerCaches = passStorage.layers[data.layerIndex];
                    auto& renderBackend = context.getRenderBackend();
                    auto& cmdList = context.getCommandList();

                    ensureMipPipeline(rendererContext, renderBackend, data.kind, storage);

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

                    MipBindGroupCaches& caches = data.isSource ? layerCaches.sourceMipCaches : layerCaches.targetMipCaches;
                    for (uint32_t dstMip = 1; dstMip < data.mipCount; ++dstMip)
                    {
                        insertMipBarrier(dstMip - 1u, 1u, rhi::ResourceState::Compute_Shader_Storage_Write, rhi::ResourceState::Compute_Shader_Sampled);

                        rhi::TextureView* src = context.getTexture(data.mips[dstMip - 1u]);
                        rhi::TextureView* dst = context.getTexture(data.mips[dstMip]);
                        BindGroupCache<3>& cache = caches[dstMip];
                        if (cache.needUpdate(src, dst, data.dirtySlotBuffer))
                        {
                            cache.update(renderBackend, *storage.mipLayout, [&](rhi::BindGroup& bindGroup)
                            {
                                PassBindGroupWriter writer(getMipBindings(data.kind));
                                writer.setTexture("SrcMip", src);
                                writer.setTexture("DstMip", dst);
                                writer.setBuffer("DirtyLayers", data.dirtySlotBuffer);
                                writer.apply(bindGroup);
                            });
                        }

                        const uint32_t dstSize = std::max(data.tileSize >> dstMip, 1u);
                        const uint32_t groupCount = (dstSize + 7u) / 8u;
                        context.beginPass();
                        ScopedGlobalBindGroupRestore restoreGlobal(context, rendererContext, rhi::PipelineBindPoint::Compute);
                        cmdList.bindPipeline(storage.mipPipeline.get());
                        cmdList.setBindGroup(
                            0, rhi::PipelineBindPoint::Compute,
                            &storage.mipPipeline->getLayout(), cache.getBindGroup(), {});
                        cmdList.dispatch(groupCount, groupCount, data.dirtySlotCount);
                        context.endPass();
                    }

                    // 还原成 RG 认为的整张纹理处于写状态
                    insertMipBarrier(0u, data.mipCount - 1u, rhi::ResourceState::Compute_Shader_Sampled, rhi::ResourceState::Compute_Shader_Storage_Write);
                },
                rg::PassFlags::Skip_Begin_Pass | rg::PassFlags::Skip_End_Pass);
            return texture;
        }

        // 墨卡托重投影: 派发的线程组 x、y 覆盖一块瓦片(tileSize / 8 × tileSize / 8), z 方向的组数是本帧的重投影任务数,
        // 每个任务生成一块目标瓦片。着色器读任务缓冲里的参数和源层号, 从源数组采样, 写进目标数组的对应层。
        rg::TextureHandle addReprojectPass(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            GlobeManager& globeManager,
            GlobeLayer& layer,
            LayerKind kind,
            uint32_t layerIndex,
            rg::TextureHandle source,
            rg::TextureHandle target)
        {
            const bool isImagery = kind == LayerKind::Imagery;
            const uint32_t layerCount = layer.getTarget().slotCount;

            renderGraph.addComputePass<ReprojectPassData>(
                isImagery ? "GlobeImageryReproject"_hs : "GlobeElevationReproject"_hs,
                [&](rg::RenderGraph::Builder& builder, ReprojectPassData& data)
                {
                    builder.markSideEffect();

                    data.kind = kind;
                    data.layerIndex = layerIndex;
                    data.tileSize = layer.getTarget().tileSize;
                    data.jobBuffer = layer.getJobBuffer();
                    data.sampler = globeManager.getImagerySampler();
                    data.jobCount = layer.getReprojectJobCount();
                    data.source = builder.sample(source);

                    rg::TextureHandle targetView = builder.createSubTexture(
                        isImagery ? "GlobeImageryReprojectView"_hs : "GlobeElevationReprojectView"_hs,
                        target,
                        makeMipViewDesc(0, layerCount, kind));
                    data.target = builder.storage(targetView, rg::AccessType::Write_Only);
                    target = builder.syncTextures(data.target, target);
                },
                [&rendererContext](rg::ExecuteContext& context, ReprojectPassData& data)
                {
                    auto& passStorage = rendererContext.getPassStorage().getOrCreate<GlobeImageryPass, GlobeImageryPassStorage>();
                    KindStorage& storage = passStorage.kinds[static_cast<uint32_t>(data.kind)];
                    LayerCaches& layerCaches = passStorage.layers[data.layerIndex];
                    auto& renderBackend = context.getRenderBackend();
                    auto& cmdList = context.getCommandList();

                    ensureReprojectPipeline(rendererContext, renderBackend, data.kind, storage);

                    rhi::TextureView* sourceView = context.getTexture(data.source);
                    rhi::TextureView* targetView = context.getTexture(data.target);
                    if (layerCaches.reprojectCache.needUpdate(sourceView, data.sampler, targetView, data.jobBuffer))
                    {
                        layerCaches.reprojectCache.update(renderBackend, *storage.reprojectLayout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(getReprojectBindings(data.kind));
                            writer.setTexture("SourceTiles", sourceView);
                            writer.setSampler("SourceSampler", data.sampler);
                            writer.setTexture("TargetTiles", targetView);
                            writer.setBuffer("Jobs", data.jobBuffer);
                            writer.apply(bindGroup);
                        });
                    }

                    ScopedGlobalBindGroupRestore restoreGlobal(context, rendererContext, rhi::PipelineBindPoint::Compute);
                    cmdList.bindPipeline(storage.reprojectPipeline.get());
                    cmdList.setBindGroup(
                        0, rhi::PipelineBindPoint::Compute,
                        &storage.reprojectPipeline->getLayout(), layerCaches.reprojectCache.getBindGroup(), {});
                    cmdList.dispatch(data.tileSize / 8u, data.tileSize / 8u, data.jobCount);
                });
            return target;
        }

        // 一个图层的 pass 编排: 按有没有对应工作决定是否加入各个 pass, 并把 render graph 的纹理句柄依次传下去
        // (源数组 mip → 重投影读源写目标 → 目标 mip), 这样图会自动排好依赖顺序。
        void addLayerPasses(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            GlobeManager& globeManager,
            GlobeLayer& layer,
            uint32_t layerIndex,
            uint32_t sceneId)
        {
            const LayerKind kind = layer.getKind();
            const bool isImagery = kind == LayerKind::Imagery;
            GlobeTextureArray* sourceArray = layer.getSourceArray();

            const bool hasTargetWork = !layer.getTarget().dirtySlots.empty();
            const bool hasSourceWork = sourceArray && !sourceArray->dirtySlots.empty();
            const bool hasReprojectWork = layer.getReprojectJobCount() > 0;

            static const std::array<HString, kMaxGlobeImageryLayers + 1> targetNames = {
                "GlobeImageryLayer0"_hs, "GlobeImageryLayer1"_hs, "GlobeImageryLayer2"_hs,
                "GlobeImageryLayer3"_hs, "GlobeElevationLayer"_hs
            };
            static const std::array<HString, kMaxGlobeImageryLayers + 1> sourceNames = {
                "GlobeImagerySource0"_hs, "GlobeImagerySource1"_hs, "GlobeImagerySource2"_hs,
                "GlobeImagerySource3"_hs, "GlobeElevationSource"_hs
            };
            const HString targetKey = targetNames[layerIndex](sceneId);
            const HString sourceKey = sourceNames[layerIndex](sceneId);
            auto importTextureIfNeeded = [&](HString key, rhi::TextureView* view)
            {
                rg::Blackboard& blackboard = renderGraph.getBlackboard();
                rg::TextureHandle handle = blackboard.get<rg::TextureHandle>(key);
                if (!handle.isValid())
                {
                    handle = renderGraph.importTexture(key, view, rhi::ResourceState::Shader_Sampled);
                    blackboard.put(key, handle);
                }
                return handle;
            };

            rg::TextureHandle target;
            if (hasTargetWork)
            {
                target = importTextureIfNeeded(targetKey, layer.getTarget().storageView.get());
            }

            if (hasSourceWork || hasReprojectWork)
            {
                rg::TextureHandle source = importTextureIfNeeded(sourceKey, sourceArray->storageView.get());
                if (hasSourceWork)
                    source = addMipChainPass(renderGraph, rendererContext, source, *sourceArray, kind, layerIndex, true);
                renderGraph.getBlackboard().put(sourceKey, source);
                if (hasReprojectWork)
                    target = addReprojectPass(renderGraph, rendererContext, globeManager, layer, kind, layerIndex, source, target);
            }

            if (hasTargetWork && isImagery)
                target = addMipChainPass(renderGraph, rendererContext, target, layer.getTarget(), kind, layerIndex, false);
            if (target.isValid())
                renderGraph.getBlackboard().put(targetKey, target);
        }
    }

    // 入口, 由 SceneRenderer 在 globeManager->hasLayerWork() 为真时调用: 先影像后高程, 各自加入需要的 pass
    void GlobeImageryPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        GlobeManager& globeManager,
        uint32_t sceneId)
    {
        for (uint32_t index = 0; index < kMaxGlobeImageryLayers; ++index)
        {
            if (GlobeLayer* imagery = globeManager.getImageryLayer(index))
                addLayerPasses(renderGraph, rendererContext, globeManager, *imagery, index, sceneId);
        }
        if (GlobeLayer* elevation = globeManager.getElevationLayer())
            addLayerPasses(renderGraph, rendererContext, globeManager, *elevation, kElevationLayerIndex, sceneId);
    }
}
