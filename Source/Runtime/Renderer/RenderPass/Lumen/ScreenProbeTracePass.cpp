#include <Renderer/RenderPass/Lumen/ScreenProbeTracePass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <bit>
#include <Renderer/RenderPass/Lumen/ScreenProbeConstants.h>
#include <Renderer/Proxy/Environment/SkyLightProxy.h>
#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/Lumen/GlobalDistanceField.h>
#include <Renderer/Lumen/LumenScene.h>

#include <RenderBase/RenderBackend.h>
#include <RenderBase/GpuResource/DistanceFieldBrickAtlas.h>

#include <ScreenProbeTrace.generated.h>

namespace hyp
{
    namespace
    {
        // 跟 Shader/ScreenProbe/ScreenProbeCommon.slang 里的同名常量必须保持一致
        constexpr uint32_t kScreenProbeTracingOctahedronResolution = 8u;

        // UE Lumen::GetMaxTraceDistance() 出厂值 20000cm, 本引擎单位是米, 见
        // Document/Lumen_ScreenProbeGather_Plan.md §6
        constexpr float kMaxWorldTraceDistanceMeters = 200.0f;

        // 跟 Shader/ScreenProbe/ScreenProbeTrace.slang 里的 ScreenProbeTracePushConstants 逐字段
        // 对应, 布尔标志压进 traceFlags 低 3 位——见该文件顶部注释, push constant 卡在
        // rhi::kImmediateDataSize(64 字节硬上限)
        struct ScreenProbeTracePushConstants
        {
            uint2 viewRectMin;
            uint2 viewExtent;
            float2 hzbUvFactor;
            float2 hzbBaseTexelSize;
            uint32_t atlasWidth;
            uint32_t numUniformProbes;
            uint32_t maxNumAdaptiveProbes;
            uint32_t traceFlags;
            float maxWorldTraceDistance;
            int32_t gdfAtlasBrickGridExtent;
            int32_t mdfAtlasBrickGridExtent;
        };
        static_assert(sizeof(ScreenProbeTracePushConstants) == 60);

        constexpr uint32_t kScreenProbeTraceFlagScreenTraceEnabled = 1u << 0;
        constexpr uint32_t kScreenProbeTraceFlagDepthHistoryValid = 1u << 1;
        constexpr uint32_t kScreenProbeTraceFlagGdfTraceEnabled = 1u << 2;
    }

    struct ScreenProbeTraceData
    {
        uint32_t viewId;
        ScreenProbeTracePushConstants constants;
        const rhi::BindGroup* instanceDataBindGroup;
        bool useSceneColorHistory;
        bool gdfEnabled;
        rg::BufferHandle meshShapeData;
        rg::BufferHandle meshInstanceData;
        rg::BufferHandle gdfIndirection;
        rg::TextureHandle gdfAtlas;
        rg::BufferHandle objectGrid;
        rg::BufferHandle cardPages;
        rg::TextureHandle mdfBrickAtlas;
        rg::TextureHandle cardNormalAtlas;
        rg::TextureHandle cardDepthAtlas;
        rg::TextureHandle cardFinalLightingAtlas;
        rg::TextureHandle cardAlbedoAtlas;
        rg::TextureHandle cardEmissiveAtlas;
        rg::TextureHandle cardDirectLightingAtlas;
        rg::TextureHandle cardIndirectLightingAtlas;
        rg::TextureHandle probeSceneDepth;
        rg::TextureHandle probeWorldNormal;
        rg::TextureHandle probeWorldSpeed;
        rg::TextureHandle rayInfos;
        rg::TextureHandle sceneDepth;
        rg::TextureHandle sceneHZB;
        rg::TextureHandle velocity;
        rg::TextureHandle taaHistory;
        rg::TextureHandle sceneDepthHistory;
        rg::TextureHandle skyLightPrefilter;
        rg::BufferHandle skyLightData;
        rg::TextureHandle blueNoise;
        rg::TextureHandle traceRadiance;
        rg::TextureHandle traceHit;
        rg::BufferHandle adaptiveProbePosAndTileIndices;
        rg::BufferHandle adaptiveProbeTotalAndTileCounts;
        rg::BufferHandle indirectArgs;
    };

    struct ScreenProbeTraceStorage
    {
        std::shared_ptr<PassShader> traceShader;
        TRefCountPtr<rhi::BindGroupLayout> traceLayout;
        TRefCountPtr<rhi::Pipeline> tracePipeline;
        std::vector<BindGroupCache<32>> traceCaches;
        // GDF 追踪没启用时的占位, 只为让 bind group 完整
        TRefCountPtr<rhi::Buffer> dummyStorageBuffer;

    };

    void ScreenProbeTracePass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view,
        const CameraProxy& camera,
        SceneHistory& sceneHistory,
        const LumenSceneUpdateResult& lumenUpdate
    )
    {
        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        const uint2 viewRectMin(static_cast<uint32_t>(viewport.x), static_cast<uint32_t>(viewport.y));
        const uint2 viewExtent(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w));

        const uint2 tileGridSize = getScreenProbeTileGridSize(viewExtent);
        const uint2 atlasViewSize = getScreenProbeAtlasViewSize(tileGridSize);

        const uint2 hzbBaseExtent(
            std::max(std::bit_ceil(viewExtent.x) >> 1, 1u),
            std::max(std::bit_ceil(viewExtent.y) >> 1, 1u));
        const float2 hzbUvFactor(
            float(viewExtent.x) / float(2u * hzbBaseExtent.x),
            float(viewExtent.y) / float(2u * hzbBaseExtent.y));
        const float2 hzbBaseTexelSize(1.0f / float(hzbBaseExtent.x), 1.0f / float(hzbBaseExtent.y));

        sceneHistory.ensureSceneDepthHistory(viewExtent);

        // 屏幕命中读取上一帧场景颜色历史，历史无效时跳过屏幕追踪。
        sceneHistory.ensureSceneColorHistory(viewExtent);
        const bool useSceneColorHistory = sceneHistory.isSceneColorHistoryValid();
        const bool depthHistoryValid = sceneHistory.isSceneDepthHistoryValid();
        const bool screenTraceEnabled = useSceneColorHistory && depthHistoryValid && !scene.getDisableScreenTrace();

        SkyLightProxy* activeSkyLight = scene.getActiveSkyLightProxy();
        TextureProxy* skyLightPrefilterProxy = activeSkyLight ? activeSkyLight->getSpecularPrefilter() : nullptr;

        const bool gdfEnabled = lumenUpdate.ready;
        int32_t gdfAtlasBrickGridExtent = 0;
        int32_t mdfAtlasBrickGridExtent = 0;
        if (gdfEnabled)
        {
            RenderBackend& renderBackend = rendererContext.getRenderBackend();
            DistanceFieldBrickAtlas& gdfAtlasPool = scene.getLumenScene()->getGlobalDistanceFieldBrickAtlas();
            gdfAtlasBrickGridExtent = gdfAtlasPool.getBrickGridExtent().x;
            DistanceFieldBrickAtlas& mdfAtlasPool = renderBackend.getMeshDistanceFieldBrickAtlas();
            mdfAtlasBrickGridExtent = mdfAtlasPool.getBrickGridExtent().x;
        }

        const rhi::BindGroup* instanceDataBindGroup = &scene.getInstanceDataBindGroup();

        renderGraph.addComputePass<ScreenProbeTraceData>(
            "ScreenProbeTrace"_hs,
            [&](rg::RenderGraph::Builder& builder, ScreenProbeTraceData& data)
            {
                data.viewId = viewId;
                data.constants.viewRectMin = viewRectMin;
                data.constants.viewExtent = viewExtent;
                data.constants.atlasWidth = atlasViewSize.x;
                data.constants.numUniformProbes = tileGridSize.x * tileGridSize.y;
                data.constants.maxNumAdaptiveProbes = getScreenProbeMaxNumAdaptiveProbes(tileGridSize);
                data.constants.traceFlags =
                    (screenTraceEnabled ? kScreenProbeTraceFlagScreenTraceEnabled : 0u)
                    | (depthHistoryValid ? kScreenProbeTraceFlagDepthHistoryValid : 0u)
                    | (gdfEnabled ? kScreenProbeTraceFlagGdfTraceEnabled : 0u);
                data.constants.maxWorldTraceDistance = kMaxWorldTraceDistanceMeters;
                data.constants.hzbUvFactor = hzbUvFactor;
                data.constants.hzbBaseTexelSize = hzbBaseTexelSize;
                data.constants.gdfAtlasBrickGridExtent = gdfAtlasBrickGridExtent;
                data.constants.mdfAtlasBrickGridExtent = mdfAtlasBrickGridExtent;
                data.instanceDataBindGroup = instanceDataBindGroup;
                data.useSceneColorHistory = useSceneColorHistory;
                data.gdfEnabled = gdfEnabled;

                auto& blackboard = builder.getBlackboard();
                data.probeSceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeSceneDepth"_hs(viewId)));
                data.probeWorldNormal = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeWorldNormal"_hs(viewId)));
                data.probeWorldSpeed = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeWorldSpeed"_hs(viewId)));
                data.rayInfos = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeRayInfos"_hs(viewId)));
                data.sceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId)));
                data.sceneHZB = builder.sample(blackboard.get<rg::TextureHandle>("SceneHZB"_hs(viewId)));
                data.velocity = builder.sample(blackboard.get<rg::TextureHandle>("Velocity"_hs(viewId)));
                if (useSceneColorHistory)
                    data.taaHistory = builder.sample(getOrImportTexture(builder, "SceneColorHistoryRead"_hs(viewId), &sceneHistory.getSceneColorHistoryReadView()));
                data.sceneDepthHistory = builder.sample(getOrImportTexture(builder, "SceneDepthHistory"_hs(viewId), &sceneHistory.getSceneDepthHistoryView()));
                rhi::TextureView& skyLightPrefilterView = skyLightPrefilterProxy
                    ? skyLightPrefilterProxy->getTextureView()
                    : rendererContext.getRenderBackend().getDefaultResources().getBlackTextureCubeView();
                const HString skyLightPrefilterKey = skyLightPrefilterProxy
                    ? "ActiveSkyLightPrefilter"_hs(scene.getSceneId()) : "DefaultBlackCube"_hs;
                data.skyLightPrefilter = builder.sample(getOrImportTexture(builder, skyLightPrefilterKey, &skyLightPrefilterView));
                rhi::Buffer& skyLightDataBuffer = activeSkyLight
                    ? activeSkyLight->getDataBuffer()
                    : rendererContext.getRenderBackend().getDefaultResources().getDummyStorageBuffer();
                data.skyLightData = builder.accessBuffer(
                    getOrImportBuffer(builder, "SkyLightData"_hs(scene.getSceneId()), &skyLightDataBuffer),
                    rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.blueNoise = builder.sample(getOrImportTexture(builder, "BlueNoiseVec2Texture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlueNoiseVec2View()));

                if (gdfEnabled)
                {
                    RenderBackend& renderBackend = rendererContext.getRenderBackend();
                    DistanceFieldBrickAtlas& gdfAtlasPool = scene.getLumenScene()->getGlobalDistanceFieldBrickAtlas();
                    GlobalDistanceField& gdf = camera.getGlobalDistanceField();
                    DistanceFieldBrickAtlas& mdfAtlasPool = renderBackend.getMeshDistanceFieldBrickAtlas();

                    data.meshShapeData = builder.accessBuffer(
                        getOrImportBuffer(builder, "MeshShapeDataTable"_hs, renderBackend.getMeshShapeDataTable().getBuffer()),
                        rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshInstanceData = builder.accessBuffer(
                        getOrImportBuffer(builder, "SceneMeshInstanceData"_hs(scene.getSceneId()), &scene.getMeshInstanceDataBuffer()),
                        rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.gdfIndirection = builder.accessBuffer(
                        getOrImportBuffer(builder, "GlobalDistanceFieldIndirection"_hs(camera.getViewId()), gdf.getIndirectionBuffer()),
                        rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.gdfAtlas = builder.sample(
                        getOrImportTexture(builder, "GlobalDistanceFieldAtlas"_hs(camera.getViewId()), &gdfAtlasPool.getAtlasTextureView()));
                    data.mdfBrickAtlas = builder.sample(
                        getOrImportTexture(builder, "SparseBrickAtlas"_hs, &mdfAtlasPool.getAtlasTextureView()));
                    data.objectGrid = builder.accessBuffer(
                        getOrImportBuffer(builder, "GlobalDistanceFieldObjectGrid"_hs(camera.getViewId()), gdf.getObjectGridBuffer()),
                        rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cardPages = builder.accessBuffer(lumenUpdate.cardPages, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cardNormalAtlas = builder.sample(lumenUpdate.cardNormalAtlas);
                    data.cardDepthAtlas = builder.sample(lumenUpdate.cardDepthAtlas);
                    data.cardFinalLightingAtlas = builder.sample(lumenUpdate.cardFinalLightingAtlas);
                    data.cardAlbedoAtlas = builder.sample(lumenUpdate.cardAlbedoAtlas);
                    data.cardEmissiveAtlas = builder.sample(lumenUpdate.cardEmissiveAtlas);
                    data.cardDirectLightingAtlas = builder.sample(lumenUpdate.cardDirectLightingAtlas);
                    data.cardIndirectLightingAtlas = builder.sample(lumenUpdate.cardIndirectLightingAtlas);
                }

                data.adaptiveProbePosAndTileIndices = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("AdaptiveScreenProbePosAndTileIndices"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.adaptiveProbeTotalAndTileCounts = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("AdaptiveScreenProbeTotalAndTileCounts"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.indirectArgs = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("ScreenProbeIndirectArgs"_hs(viewId)), rhi::BufferUsage::Indirect, rg::AccessType::Read_Only);

                rhi::TextureDesc radianceDesc;
                radianceDesc.type = rhi::TextureType::Texture_2D;
                radianceDesc.format = rhi::TextureFormat::RG11B10_UFLOAT;
                radianceDesc.extent = {
                    atlasViewSize.x * kScreenProbeTracingOctahedronResolution,
                    atlasViewSize.y * kScreenProbeTracingOctahedronResolution,
                    1u };
                radianceDesc.mipCount = 1u;
                radianceDesc.layerCount = 1u;
                radianceDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
                auto traceRadiance = builder.createTexture("ScreenProbeTraceRadiance"_hs(viewId), radianceDesc);

                rhi::TextureDesc hitDesc = radianceDesc;
                hitDesc.format = rhi::TextureFormat::R32_UINT;
                auto traceHit = builder.createTexture("ScreenProbeTraceHit"_hs(viewId), hitDesc);

                data.traceRadiance = builder.storage(traceRadiance, rg::AccessType::Write_Only);
                data.traceHit = builder.storage(traceHit, rg::AccessType::Write_Only);

                blackboard.put("ScreenProbeTraceRadiance"_hs(viewId), data.traceRadiance);
                blackboard.put("ScreenProbeTraceHit"_hs(viewId), data.traceHit);
            },
            [&rendererContext](rg::ExecuteContext& context, ScreenProbeTraceData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<ScreenProbeTracePass, ScreenProbeTraceStorage>();
                auto& renderBackend = context.getRenderBackend();

                if (!storage.traceShader)
                {
                    storage.traceShader = std::make_shared<PassShader>(
                        renderBackend.getDevice(),
                        "ScreenProbeTrace",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(ScreenProbeTrace, Compute)));
                    storage.traceLayout = createPassBindGroupLayout(renderBackend, generated::kScreenProbeTrace_Bindings);
                    storage.tracePipeline = createComputePipeline(rendererContext, storage.traceShader->getVariant(), *storage.traceLayout, &rendererContext.getInstanceDataBindGroupLayout());
                }

                if (storage.traceCaches.size() <= data.viewId)
                    storage.traceCaches.resize(data.viewId + 1u);
                auto& cache = storage.traceCaches[data.viewId];

                auto& defaultResources = renderBackend.getDefaultResources();
                const rhi::TextureView* probeSceneDepth = context.getTexture(data.probeSceneDepth);
                const rhi::TextureView* probeWorldNormal = context.getTexture(data.probeWorldNormal);
                const rhi::TextureView* probeWorldSpeed = context.getTexture(data.probeWorldSpeed);
                const rhi::TextureView* rayInfos = context.getTexture(data.rayInfos);
                const rhi::TextureView* sceneDepth = context.getTexture(data.sceneDepth);
                const rhi::TextureView* sceneHZB = context.getTexture(data.sceneHZB);
                const rhi::TextureView* velocity = context.getTexture(data.velocity);
                const rhi::TextureView* taaHistory = data.useSceneColorHistory
                    ? context.getTexture(data.taaHistory)
                    : &defaultResources.getBlackTextureView();
                const rhi::TextureView* sceneDepthHistory = context.getTexture(data.sceneDepthHistory);
                const rhi::TextureView* skyLightPrefilter = context.getTexture(data.skyLightPrefilter);
                rhi::Buffer* skyLightData = context.getBuffer(data.skyLightData);
                const rhi::TextureView* blueNoise = context.getTexture(data.blueNoise);
                rhi::TextureView* traceRadiance = context.getTexture(data.traceRadiance);
                rhi::TextureView* traceHit = context.getTexture(data.traceHit);
                rhi::Buffer* adaptiveProbePosAndTileIndices = context.getBuffer(data.adaptiveProbePosAndTileIndices);
                rhi::Buffer* adaptiveProbeTotalAndTileCounts = context.getBuffer(data.adaptiveProbeTotalAndTileCounts);
                rhi::Buffer* indirectArgs = context.getBuffer(data.indirectArgs);
                rhi::Sampler* pointClampSampler = renderBackend.getSamplerCache().getPointClampNoMip();
                rhi::Sampler* linearClampSampler = renderBackend.getSamplerCache().getLinearClampNoMip();

                if (!storage.dummyStorageBuffer)
                {
                    rhi::BufferDesc dummyDesc;
                    dummyDesc.size = 256;
                    dummyDesc.usage = rhi::BufferUsage::Storage;
                    storage.dummyStorageBuffer = renderBackend.getDevice().createBuffer(dummyDesc, rhi::MemoryType::Gpu_Only);
                    storage.dummyStorageBuffer->setDebugName("ScreenProbeTrace.DummyStorageBuffer");
                }
                rhi::Buffer* dummyStorageBuffer = storage.dummyStorageBuffer.get();
                const rhi::TextureView* blackTexture = &defaultResources.getBlackTextureView();

                rhi::Buffer* meshShapeData = data.gdfEnabled ? context.getBuffer(data.meshShapeData) : dummyStorageBuffer;
                rhi::Buffer* meshInstanceData = data.gdfEnabled ? context.getBuffer(data.meshInstanceData) : dummyStorageBuffer;
                rhi::Buffer* gdfIndirection = data.gdfEnabled ? context.getBuffer(data.gdfIndirection) : dummyStorageBuffer;
                const rhi::TextureView* gdfAtlas = data.gdfEnabled ? context.getTexture(data.gdfAtlas) : &defaultResources.getBlackTexture3DView();
                const rhi::TextureView* mdfBrickAtlas = data.gdfEnabled ? context.getTexture(data.mdfBrickAtlas) : &defaultResources.getBlackTexture3DView();
                rhi::Buffer* objectGrid = data.gdfEnabled ? context.getBuffer(data.objectGrid) : dummyStorageBuffer;
                rhi::Buffer* cardPages = data.gdfEnabled ? context.getBuffer(data.cardPages) : dummyStorageBuffer;
                const rhi::TextureView* cardNormalAtlas = data.gdfEnabled ? context.getTexture(data.cardNormalAtlas) : blackTexture;
                const rhi::TextureView* cardDepthAtlas = data.gdfEnabled ? context.getTexture(data.cardDepthAtlas) : blackTexture;
                const rhi::TextureView* cardFinalLightingAtlas = data.gdfEnabled ? context.getTexture(data.cardFinalLightingAtlas) : blackTexture;
                const rhi::TextureView* cardAlbedoAtlas = data.gdfEnabled ? context.getTexture(data.cardAlbedoAtlas) : blackTexture;
                const rhi::TextureView* cardEmissiveAtlas = data.gdfEnabled ? context.getTexture(data.cardEmissiveAtlas) : blackTexture;
                const rhi::TextureView* cardDirectLightingAtlas = data.gdfEnabled ? context.getTexture(data.cardDirectLightingAtlas) : blackTexture;
                const rhi::TextureView* cardIndirectLightingAtlas = data.gdfEnabled ? context.getTexture(data.cardIndirectLightingAtlas) : blackTexture;

                if (cache.needUpdate(
                        probeSceneDepth, probeWorldNormal, probeWorldSpeed, rayInfos, adaptiveProbePosAndTileIndices, adaptiveProbeTotalAndTileCounts, sceneDepth,
                        sceneHZB, velocity, taaHistory, sceneDepthHistory, skyLightPrefilter, skyLightData, blueNoise,
                        pointClampSampler, linearClampSampler, traceRadiance, traceHit,
                        meshShapeData, meshInstanceData, gdfIndirection, gdfAtlas, mdfBrickAtlas, cardNormalAtlas, cardDepthAtlas,
                        objectGrid, cardPages, cardFinalLightingAtlas, cardAlbedoAtlas, cardEmissiveAtlas,
                        cardDirectLightingAtlas, cardIndirectLightingAtlas))
                {
                    cache.update(renderBackend, *storage.traceLayout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kScreenProbeTrace_Bindings);
                        writer.setTexture("ScreenProbeSceneDepth", probeSceneDepth);
                        writer.setTexture("ScreenProbeWorldNormal", probeWorldNormal);
                        writer.setTexture("ScreenProbeWorldSpeed", probeWorldSpeed);
                        writer.setTexture("ScreenProbeRayInfos", rayInfos);
                        writer.setBuffer("AdaptiveScreenProbePosAndTileIndices", adaptiveProbePosAndTileIndices);
                        writer.setBuffer("AdaptiveScreenProbeTotalAndTileCounts", adaptiveProbeTotalAndTileCounts);
                        writer.setTexture("SceneDepthImage", sceneDepth);
                        writer.setTexture("SceneHZBImage", sceneHZB);
                        writer.setTexture("VelocityImage", velocity);
                        writer.setTexture("SceneColorHistory", taaHistory);
                        writer.setTexture("SceneDepthHistory", sceneDepthHistory);
                        writer.setTexture("SkyLightPrefilter", skyLightPrefilter);
                        writer.setBuffer("SkyLightData", skyLightData);
                        writer.setTexture("BlueNoiseVec2Texture", blueNoise);
                        writer.setSampler("PointClampSampler", pointClampSampler);
                        writer.setSampler("LinearSampler", linearClampSampler);
                        writer.setTexture("TraceRadiance", traceRadiance);
                        writer.setTexture("TraceHit", traceHit);
                        writer.setBuffer("MeshShapeData", meshShapeData);
                        writer.setBuffer("MeshInstanceDataBuffer", meshInstanceData);
                        writer.setBuffer("GdfIndirection", gdfIndirection);
                        writer.setTexture("GdfAtlas", gdfAtlas);
                        writer.setTexture("MeshDistanceFieldBrickAtlas", mdfBrickAtlas);
                        writer.setTexture("CardNormalAtlas", cardNormalAtlas);
                        writer.setTexture("CardDepthAtlas", cardDepthAtlas);
                        writer.setBuffer("ObjectGrid", objectGrid);
                        writer.setBuffer("CardPages", cardPages);
                        writer.setTexture("CardFinalLightingAtlas", cardFinalLightingAtlas);
                        writer.setTexture("CardAlbedoAtlas", cardAlbedoAtlas);
                        writer.setTexture("CardEmissiveAtlas", cardEmissiveAtlas);
                        writer.setTexture("CardDirectLightingAtlas", cardDirectLightingAtlas);
                        writer.setTexture("CardIndirectLightingAtlas", cardIndirectLightingAtlas);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(storage.tracePipeline.get());
                auto& viewDataManager = rendererContext.getViewDataManager();
                const uint32_t viewDataDynamicOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(1, rhi::PipelineBindPoint::Compute, &storage.tracePipeline->getLayout(), &viewDataManager.getBindGroup(), { &viewDataDynamicOffset, 1 });
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &storage.tracePipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &storage.tracePipeline->getLayout(), data.instanceDataBindGroup, {});
                cmdList.setImmediateData(
                    &storage.tracePipeline->getLayout(), 0,
                    std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&data.constants), sizeof(data.constants)));
                cmdList.dispatchIndirect(indirectArgs, 0);
            });
    }

}
