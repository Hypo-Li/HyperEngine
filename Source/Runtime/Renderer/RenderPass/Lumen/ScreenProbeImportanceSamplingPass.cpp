#include <Renderer/RenderPass/Lumen/ScreenProbeImportanceSamplingPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeConstants.h>

#include <RenderBase/RenderBackend.h>

#include <ScreenProbeBRDFPDF.generated.h>
#include <ScreenProbeLightingPDF.generated.h>
#include <ScreenProbeLightingHistoryCopy.generated.h>
#include <ScreenProbeGenerateRays.generated.h>

namespace hyp
{
    namespace
    {
        // 跟 Shader/ScreenProbe/ScreenProbeCommon.slang 里的同名常量必须保持一致
        constexpr uint32_t kNumSHCoefficients = 9u;
        constexpr uint32_t kScreenProbeGatherOctahedronResolution = 8u;

        // 跟 Shader/ScreenProbe/ScreenProbeBRDFPDF.slang 里的 ScreenProbeBRDFPDFPushConstants 逐字段对应
        struct ScreenProbeBRDFPDFPushConstants
        {
            uint2 viewRectMin;
            uint2 viewExtent;
            uint32_t atlasWidth;
            uint32_t numUniformProbes;
            uint32_t maxNumAdaptiveProbes;
        };
        static_assert(sizeof(ScreenProbeBRDFPDFPushConstants) == 28);

        // 跟 Shader/ScreenProbe/ScreenProbeLightingPDF.slang 里的 ScreenProbeLightingPDFPushConstants 逐字段对应
        struct ScreenProbeLightingPDFPushConstants
        {
            uint2 viewRectMin;
            uint2 viewExtent;
            uint2 tileGridSize;
            uint32_t atlasWidth;
            uint32_t numUniformProbes;
            uint32_t maxNumAdaptiveProbes;
            uint32_t historyValid;
        };
        static_assert(sizeof(ScreenProbeLightingPDFPushConstants) == 40);

        // 跟 Shader/ScreenProbe/ScreenProbeGenerateRays.slang 里的 ScreenProbeGenerateRaysPushConstants 逐字段对应
        struct ScreenProbeGenerateRaysPushConstants
        {
            uint32_t atlasWidth;
            uint32_t numUniformProbes;
            uint32_t maxNumAdaptiveProbes;
        };
        static_assert(sizeof(ScreenProbeGenerateRaysPushConstants) == 12);
    }

    struct ScreenProbeBRDFPDFData
    {
        uint32_t viewId;
        ScreenProbeBRDFPDFPushConstants constants;
        rg::TextureHandle sceneDepth;
        rg::TextureHandle gbufferA;
        rg::TextureHandle gbufferB;
        rg::TextureHandle probeSceneDepth;
        rg::BufferHandle adaptiveProbePosAndTileIndices;
        rg::BufferHandle adaptiveProbeTotalAndTileCounts;
        rg::BufferHandle indirectArgs;
        rg::BufferHandle brdfPDFSH;
    };

    struct ScreenProbeLightingPDFData
    {
        uint32_t viewId;
        ScreenProbeLightingPDFPushConstants constants;
        rg::TextureHandle probeSceneDepth;
        rg::TextureHandle probeWorldNormal;
        rg::TextureHandle velocity;
        rg::BufferHandle adaptiveProbePosAndTileIndices;
        rg::BufferHandle adaptiveProbeTotalAndTileCounts;
        rg::BufferHandle indirectArgs;
        rg::TextureHandle historyRadiance;
        rg::TextureHandle historySceneDepth;
        rg::TextureHandle lightingPDF;
    };

    struct ScreenProbeGenerateRaysData
    {
        uint32_t viewId;
        ScreenProbeGenerateRaysPushConstants constants;
        rg::TextureHandle probeSceneDepth;
        rg::BufferHandle adaptiveProbeTotalAndTileCounts;
        rg::BufferHandle indirectArgs;
        rg::BufferHandle brdfPDFSH;
        rg::TextureHandle lightingPDF;
        rg::TextureHandle rayInfos;
    };

    struct ScreenProbeLightingHistoryCopyData
    {
        uint32_t viewId;
        uint2 radianceExtent;
        rg::TextureHandle probeSceneDepth;
        rg::TextureHandle probeRadiance;
        rg::TextureHandle historyRadiance;
        rg::TextureHandle historySceneDepth;
    };

    struct ScreenProbeImportanceSamplingStorage
    {
        RenderPassStage<7> brdfPDF;
        RenderPassStage<8> lightingPDF;
        RenderPassStage<4> historyCopy;
        RenderPassStage<5> generateRays;
    };

    void ScreenProbeImportanceSamplingPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view,
        LumenHistory& lumenHistory
    )
    {
        rg::ScopedDebugGroup debugGroup(renderGraph, "ScreenProbeImportanceSampling"_hs);
        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        const uint2 viewRectMin(static_cast<uint32_t>(viewport.x), static_cast<uint32_t>(viewport.y));
        const uint2 viewExtent(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w));

        const uint2 tileGridSize = getScreenProbeTileGridSize(viewExtent);
        const uint2 atlasViewSize = getScreenProbeAtlasViewSize(tileGridSize);
        const uint32_t numUniformProbes = tileGridSize.x * tileGridSize.y;
        const uint32_t maxNumAdaptiveProbes = getScreenProbeMaxNumAdaptiveProbes(tileGridSize);


        renderGraph.addComputePass<ScreenProbeBRDFPDFData>(
            "ScreenProbeBRDFPDF"_hs,
            [&](rg::RenderGraph::Builder& builder, ScreenProbeBRDFPDFData& data)
            {
                data.viewId = viewId;
                data.constants.viewRectMin = viewRectMin;
                data.constants.viewExtent = viewExtent;
                data.constants.atlasWidth = atlasViewSize.x;
                data.constants.numUniformProbes = numUniformProbes;
                data.constants.maxNumAdaptiveProbes = maxNumAdaptiveProbes;

                auto& blackboard = builder.getBlackboard();
                data.sceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId)));
                data.gbufferA = builder.sample(blackboard.get<rg::TextureHandle>("GBufferA"_hs(viewId)));
                data.gbufferB = builder.sample(blackboard.get<rg::TextureHandle>("GBufferB"_hs(viewId)));
                data.probeSceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeSceneDepth"_hs(viewId)));
                data.adaptiveProbePosAndTileIndices = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("AdaptiveScreenProbePosAndTileIndices"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.adaptiveProbeTotalAndTileCounts = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("AdaptiveScreenProbeTotalAndTileCounts"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.indirectArgs = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("ScreenProbeIndirectArgs"_hs(viewId)), rhi::BufferUsage::Indirect, rg::AccessType::Read_Only);

                auto brdfPDFSH = builder.createBuffer(
                    "ScreenProbeBRDFPDFSH"_hs(viewId),
                    rhi::BufferDesc{ uint64_t(atlasViewSize.x) * atlasViewSize.y * kNumSHCoefficients * sizeof(float), rhi::BufferUsage::Storage });
                data.brdfPDFSH = builder.accessBuffer(brdfPDFSH, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                blackboard.put("ScreenProbeBRDFPDFSH"_hs(viewId), data.brdfPDFSH);
            },
            [&rendererContext](rg::ExecuteContext& context, ScreenProbeBRDFPDFData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<ScreenProbeImportanceSamplingPass, ScreenProbeImportanceSamplingStorage>();
                auto& renderBackend = context.getRenderBackend();

                storage.brdfPDF.ensureInitialized(rendererContext, "ScreenProbeBRDFPDF",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(ScreenProbeBRDFPDF, Compute)),
                    generated::kScreenProbeBRDFPDF_Bindings,
                    [&](ShaderVariant variant, const rhi::BindGroupLayout& layout)
                    {
                        return createComputePipeline(rendererContext, variant, layout);
                    });

                const rhi::TextureView* sceneDepth = context.getTexture(data.sceneDepth);
                const rhi::TextureView* gbufferA = context.getTexture(data.gbufferA);
                const rhi::TextureView* gbufferB = context.getTexture(data.gbufferB);
                const rhi::TextureView* probeSceneDepth = context.getTexture(data.probeSceneDepth);
                rhi::Buffer* adaptiveProbePosAndTileIndices = context.getBuffer(data.adaptiveProbePosAndTileIndices);
                rhi::Buffer* adaptiveProbeTotalAndTileCounts = context.getBuffer(data.adaptiveProbeTotalAndTileCounts);
                rhi::Buffer* indirectArgs = context.getBuffer(data.indirectArgs);
                rhi::Buffer* brdfPDFSH = context.getBuffer(data.brdfPDFSH);

                auto* bindGroup = storage.brdfPDF.getOrUpdateBindGroup(renderBackend, data.viewId, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(generated::kScreenProbeBRDFPDF_Bindings);
                    writer.setTexture("SceneDepth", sceneDepth);
                    writer.setTexture("GbufferAImage", gbufferA);
                    writer.setTexture("GbufferBImage", gbufferB);
                    writer.setTexture("ScreenProbeSceneDepth", probeSceneDepth);
                    writer.setBuffer("AdaptiveScreenProbePosAndTileIndices", adaptiveProbePosAndTileIndices);
                    writer.setBuffer("AdaptiveScreenProbeTotalAndTileCounts", adaptiveProbeTotalAndTileCounts);
                    writer.setBuffer("BRDFProbabilityDensityFunctionSH", brdfPDFSH);
                    writer.apply(group);
                }, sceneDepth, gbufferA, gbufferB, probeSceneDepth, adaptiveProbePosAndTileIndices, adaptiveProbeTotalAndTileCounts, brdfPDFSH);

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(storage.brdfPDF.pipeline());
                auto& viewDataManager = rendererContext.getViewDataManager();
                const uint32_t viewDataDynamicOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(1, rhi::PipelineBindPoint::Compute, &storage.brdfPDF.pipeline()->getLayout(), &viewDataManager.getBindGroup(), { &viewDataDynamicOffset, 1 });
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &storage.brdfPDF.pipeline()->getLayout(), bindGroup, {});
                cmdList.setImmediateData(
                    &storage.brdfPDF.pipeline()->getLayout(), 0,
                    std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&data.constants), sizeof(data.constants)));
                cmdList.dispatchIndirect(indirectArgs, 0);
            });

        // M7.2: 历史资源单缓冲, 按这一帧的图集尺寸 ensure(尺寸变了旧内容作废, 见
        // PostProcessState::ensureScreenProbeLightingHistory 注释); isScreenProbeLightingHistoryValid()
        // 必须在 ensure 之后读, 跟 ensureSceneDepthHistory/isSceneDepthHistoryValid 同一个调用顺序约定
        const uint2 lightingHistoryRadianceExtent(
            atlasViewSize.x * kScreenProbeGatherOctahedronResolution, atlasViewSize.y * kScreenProbeGatherOctahedronResolution);
        lumenHistory.ensureScreenProbeLightingHistory(lightingHistoryRadianceExtent, atlasViewSize);
        const bool lightingHistoryValid = lumenHistory.isScreenProbeLightingHistoryValid();

        renderGraph.addComputePass<ScreenProbeLightingPDFData>(
            "ScreenProbeLightingPDF"_hs,
            [&](rg::RenderGraph::Builder& builder, ScreenProbeLightingPDFData& data)
            {
                data.viewId = viewId;
                data.constants.viewRectMin = viewRectMin;
                data.constants.viewExtent = viewExtent;
                data.constants.tileGridSize = tileGridSize;
                data.constants.atlasWidth = atlasViewSize.x;
                data.constants.numUniformProbes = numUniformProbes;
                data.constants.maxNumAdaptiveProbes = maxNumAdaptiveProbes;
                data.constants.historyValid = lightingHistoryValid ? 1u : 0u;

                auto& blackboard = builder.getBlackboard();
                data.probeSceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeSceneDepth"_hs(viewId)));
                data.probeWorldNormal = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeWorldNormal"_hs(viewId)));
                data.velocity = builder.sample(blackboard.get<rg::TextureHandle>("Velocity"_hs(viewId)));
                data.adaptiveProbePosAndTileIndices = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("AdaptiveScreenProbePosAndTileIndices"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.adaptiveProbeTotalAndTileCounts = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("AdaptiveScreenProbeTotalAndTileCounts"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.indirectArgs = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("ScreenProbeIndirectArgs"_hs(viewId)), rhi::BufferUsage::Indirect, rg::AccessType::Read_Only);
                data.historyRadiance = builder.sample(getOrImportTexture(
                    builder, "ScreenProbeLightingHistoryRadiance"_hs(viewId), &lumenHistory.getScreenProbeLightingHistoryRadianceView()));
                data.historySceneDepth = builder.sample(getOrImportTexture(
                    builder, "ScreenProbeLightingHistorySceneDepth"_hs(viewId), &lumenHistory.getScreenProbeLightingHistorySceneDepthView()));

                rhi::TextureDesc pdfDesc;
                pdfDesc.type = rhi::TextureType::Texture_2D;
                pdfDesc.format = rhi::TextureFormat::R16_SFLOAT;
                pdfDesc.extent = { lightingHistoryRadianceExtent.x, lightingHistoryRadianceExtent.y, 1u };
                pdfDesc.mipCount = 1u;
                pdfDesc.layerCount = 1u;
                pdfDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
                auto lightingPDF = builder.createTexture("ScreenProbeLightingPDF"_hs(viewId), pdfDesc);
                data.lightingPDF = builder.storage(lightingPDF, rg::AccessType::Write_Only);
                blackboard.put("ScreenProbeLightingPDF"_hs(viewId), data.lightingPDF);
            },
            [&rendererContext](rg::ExecuteContext& context, ScreenProbeLightingPDFData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<ScreenProbeImportanceSamplingPass, ScreenProbeImportanceSamplingStorage>();
                auto& renderBackend = context.getRenderBackend();

                storage.lightingPDF.ensureInitialized(rendererContext, "ScreenProbeLightingPDF",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(ScreenProbeLightingPDF, Compute)),
                    generated::kScreenProbeLightingPDF_Bindings,
                    [&](ShaderVariant variant, const rhi::BindGroupLayout& layout)
                    {
                        return createComputePipeline(rendererContext, variant, layout);
                    });

                const rhi::TextureView* probeSceneDepth = context.getTexture(data.probeSceneDepth);
                const rhi::TextureView* probeWorldNormal = context.getTexture(data.probeWorldNormal);
                const rhi::TextureView* velocity = context.getTexture(data.velocity);
                rhi::Buffer* adaptiveProbePosAndTileIndices = context.getBuffer(data.adaptiveProbePosAndTileIndices);
                rhi::Buffer* adaptiveProbeTotalAndTileCounts = context.getBuffer(data.adaptiveProbeTotalAndTileCounts);
                rhi::Buffer* indirectArgs = context.getBuffer(data.indirectArgs);
                const rhi::TextureView* historyRadiance = context.getTexture(data.historyRadiance);
                const rhi::TextureView* historySceneDepth = context.getTexture(data.historySceneDepth);
                rhi::TextureView* lightingPDF = context.getTexture(data.lightingPDF);

                auto* bindGroup = storage.lightingPDF.getOrUpdateBindGroup(renderBackend, data.viewId, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(generated::kScreenProbeLightingPDF_Bindings);
                    writer.setTexture("ScreenProbeSceneDepth", probeSceneDepth);
                    writer.setTexture("ScreenProbeWorldNormal", probeWorldNormal);
                    writer.setTexture("VelocityImage", velocity);
                    writer.setBuffer("AdaptiveScreenProbePosAndTileIndices", adaptiveProbePosAndTileIndices);
                    writer.setBuffer("AdaptiveScreenProbeTotalAndTileCounts", adaptiveProbeTotalAndTileCounts);
                    writer.setTexture("ScreenProbeLightingHistorySceneDepth", historySceneDepth);
                    writer.setTexture("ScreenProbeLightingHistoryRadiance", historyRadiance);
                    writer.setTexture("RWLightingProbabilityDensityFunction", lightingPDF);
                    writer.apply(group);
                }, probeSceneDepth, probeWorldNormal, velocity, adaptiveProbePosAndTileIndices, adaptiveProbeTotalAndTileCounts, historyRadiance, historySceneDepth, lightingPDF);

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(storage.lightingPDF.pipeline());
                auto& viewDataManager = rendererContext.getViewDataManager();
                const uint32_t viewDataDynamicOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(1, rhi::PipelineBindPoint::Compute, &storage.lightingPDF.pipeline()->getLayout(), &viewDataManager.getBindGroup(), { &viewDataDynamicOffset, 1 });
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &storage.lightingPDF.pipeline()->getLayout(), bindGroup, {});
                cmdList.setImmediateData(
                    &storage.lightingPDF.pipeline()->getLayout(), 0,
                    std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&data.constants), sizeof(data.constants)));
                cmdList.dispatchIndirect(indirectArgs, 0);
            });

        // M7.3: 合并 BRDF PDF(M7.1)× Lighting PDF(M7.2), 产出重定向表, 留给 M7.4(Trace 接线)消费,
        // 见 Shader/ScreenProbe/ScreenProbeGenerateRays.slang 顶部注释
        renderGraph.addComputePass<ScreenProbeGenerateRaysData>(
            "ScreenProbeGenerateRays"_hs,
            [&](rg::RenderGraph::Builder& builder, ScreenProbeGenerateRaysData& data)
            {
                data.viewId = viewId;
                data.constants.atlasWidth = atlasViewSize.x;
                data.constants.numUniformProbes = numUniformProbes;
                data.constants.maxNumAdaptiveProbes = maxNumAdaptiveProbes;

                auto& blackboard = builder.getBlackboard();
                data.probeSceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeSceneDepth"_hs(viewId)));
                data.adaptiveProbeTotalAndTileCounts = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("AdaptiveScreenProbeTotalAndTileCounts"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.indirectArgs = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("ScreenProbeIndirectArgs"_hs(viewId)), rhi::BufferUsage::Indirect, rg::AccessType::Read_Only);
                data.brdfPDFSH = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("ScreenProbeBRDFPDFSH"_hs(viewId)), rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.lightingPDF = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeLightingPDF"_hs(viewId)));

                rhi::TextureDesc rayInfosDesc;
                rayInfosDesc.type = rhi::TextureType::Texture_2D;
                rayInfosDesc.format = rhi::TextureFormat::R32_UINT;
                rayInfosDesc.extent = { lightingHistoryRadianceExtent.x, lightingHistoryRadianceExtent.y, 1u };
                rayInfosDesc.mipCount = 1u;
                rayInfosDesc.layerCount = 1u;
                rayInfosDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
                auto rayInfos = builder.createTexture("ScreenProbeRayInfos"_hs(viewId), rayInfosDesc);
                data.rayInfos = builder.storage(rayInfos, rg::AccessType::Write_Only);
                blackboard.put("ScreenProbeRayInfos"_hs(viewId), data.rayInfos);
            },
            [&rendererContext](rg::ExecuteContext& context, ScreenProbeGenerateRaysData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<ScreenProbeImportanceSamplingPass, ScreenProbeImportanceSamplingStorage>();
                auto& renderBackend = context.getRenderBackend();

                storage.generateRays.ensureInitialized(rendererContext, "ScreenProbeGenerateRays",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(ScreenProbeGenerateRays, Compute)),
                    generated::kScreenProbeGenerateRays_Bindings,
                    [&](ShaderVariant variant, const rhi::BindGroupLayout& layout)
                    {
                        return createComputePipeline(rendererContext, variant, layout);
                    });

                const rhi::TextureView* probeSceneDepth = context.getTexture(data.probeSceneDepth);
                rhi::Buffer* adaptiveProbeTotalAndTileCounts = context.getBuffer(data.adaptiveProbeTotalAndTileCounts);
                rhi::Buffer* indirectArgs = context.getBuffer(data.indirectArgs);
                rhi::Buffer* brdfPDFSH = context.getBuffer(data.brdfPDFSH);
                const rhi::TextureView* lightingPDF = context.getTexture(data.lightingPDF);
                rhi::TextureView* rayInfos = context.getTexture(data.rayInfos);

                auto* bindGroup = storage.generateRays.getOrUpdateBindGroup(renderBackend, data.viewId, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(generated::kScreenProbeGenerateRays_Bindings);
                    writer.setTexture("ScreenProbeSceneDepth", probeSceneDepth);
                    writer.setBuffer("AdaptiveScreenProbeTotalAndTileCounts", adaptiveProbeTotalAndTileCounts);
                    writer.setBuffer("BRDFProbabilityDensityFunctionSH", brdfPDFSH);
                    writer.setTexture("ScreenProbeLightingPDF", lightingPDF);
                    writer.setTexture("RWStructuredImportanceSampledRayInfosForTracing", rayInfos);
                    writer.apply(group);
                }, probeSceneDepth, adaptiveProbeTotalAndTileCounts, brdfPDFSH, lightingPDF, rayInfos);

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(storage.generateRays.pipeline());
                auto& viewDataManager = rendererContext.getViewDataManager();
                const uint32_t viewDataDynamicOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(1, rhi::PipelineBindPoint::Compute, &storage.generateRays.pipeline()->getLayout(), &viewDataManager.getBindGroup(), { &viewDataDynamicOffset, 1 });
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &storage.generateRays.pipeline()->getLayout(), bindGroup, {});
                cmdList.setImmediateData(
                    &storage.generateRays.pipeline()->getLayout(), 0,
                    std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&data.constants), sizeof(data.constants)));
                cmdList.dispatchIndirect(indirectArgs, 0);
            });
    }

    void ScreenProbeImportanceSamplingPass::addLightingHistoryCopyToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view,
        LumenHistory& lumenHistory
    )
    {
        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        const uint2 viewExtent(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w));
        const uint2 tileGridSize = getScreenProbeTileGridSize(viewExtent);
        const uint2 atlasViewSize = getScreenProbeAtlasViewSize(tileGridSize);
        const uint2 radianceExtent(
            atlasViewSize.x * kScreenProbeGatherOctahedronResolution, atlasViewSize.y * kScreenProbeGatherOctahedronResolution);

        renderGraph.addComputePass<ScreenProbeLightingHistoryCopyData>(
            "ScreenProbeLightingHistoryCopy"_hs,
            [&](rg::RenderGraph::Builder& builder, ScreenProbeLightingHistoryCopyData& data)
            {
                data.viewId = viewId;
                data.radianceExtent = radianceExtent;

                auto& blackboard = builder.getBlackboard();
                data.probeSceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeSceneDepth"_hs(viewId)));
                data.probeRadiance = builder.sample(blackboard.get<rg::TextureHandle>("ScreenProbeRadianceFiltered"_hs(viewId)));
                data.historyRadiance = builder.storage(getOrImportTexture(
                    builder, "ScreenProbeLightingHistoryRadiance"_hs(viewId), &lumenHistory.getScreenProbeLightingHistoryRadianceView()), rg::AccessType::Write_Only);
                blackboard.put("ScreenProbeLightingHistoryRadiance"_hs(viewId), data.historyRadiance);
                data.historySceneDepth = builder.storage(getOrImportTexture(
                    builder, "ScreenProbeLightingHistorySceneDepth"_hs(viewId), &lumenHistory.getScreenProbeLightingHistorySceneDepthView()), rg::AccessType::Write_Only);
                blackboard.put("ScreenProbeLightingHistorySceneDepth"_hs(viewId), data.historySceneDepth);
            },
            [&rendererContext](rg::ExecuteContext& context, ScreenProbeLightingHistoryCopyData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<ScreenProbeImportanceSamplingPass, ScreenProbeImportanceSamplingStorage>();
                auto& renderBackend = context.getRenderBackend();

                storage.historyCopy.ensureInitialized(rendererContext, "ScreenProbeLightingHistoryCopy",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(ScreenProbeLightingHistoryCopy, Compute)),
                    generated::kScreenProbeLightingHistoryCopy_Bindings,
                    [&](ShaderVariant variant, const rhi::BindGroupLayout& layout)
                    {
                        return createComputePipeline(rendererContext, variant, layout);
                    });

                const rhi::TextureView* probeSceneDepth = context.getTexture(data.probeSceneDepth);
                const rhi::TextureView* probeRadiance = context.getTexture(data.probeRadiance);
                rhi::TextureView* historyRadiance = context.getTexture(data.historyRadiance);
                rhi::TextureView* historySceneDepth = context.getTexture(data.historySceneDepth);

                auto* bindGroup = storage.historyCopy.getOrUpdateBindGroup(renderBackend, data.viewId, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(generated::kScreenProbeLightingHistoryCopy_Bindings);
                    writer.setTexture("ScreenProbeSceneDepth", probeSceneDepth);
                    writer.setTexture("ScreenProbeRadiance", probeRadiance);
                    writer.setTexture("ScreenProbeLightingHistorySceneDepth", historySceneDepth);
                    writer.setTexture("ScreenProbeLightingHistoryRadiance", historyRadiance);
                    writer.apply(group);
                }, probeSceneDepth, probeRadiance, historyRadiance, historySceneDepth);

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(storage.historyCopy.pipeline());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &storage.historyCopy.pipeline()->getLayout(), bindGroup, {});
                cmdList.dispatch((data.radianceExtent.x + 7u) / 8u, (data.radianceExtent.y + 7u) / 8u, 1u);
            });

        lumenHistory.markScreenProbeLightingHistoryWritten();
    }
}
