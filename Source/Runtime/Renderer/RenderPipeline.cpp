#include <Renderer/RenderPipeline.h>
#include <Renderer/Proxy/Light/DirectionalLightProxy.h>

#include <Renderer/RenderPass/Lighting/CascadeShadowDepthPass.h>
#include <Renderer/RenderPass/OpaquePass.h>
#include <Renderer/RenderPass/HitTestPass.h>
#include <Renderer/RenderPass/DecalPass.h>
#include <Renderer/RenderPass/VirtualGeometry/VirtualGeometryRasterPass.h>
#include <Renderer/RenderPass/VirtualGeometry/VirtualGeometryResolvePass.h>
#include <Renderer/RenderPass/HZBPass.h>
#include <Renderer/RenderPass/PostProcess/AOPass.h>
#include <Renderer/RenderPass/Lighting/ShadowMaskPass.h>
#include <Renderer/RenderPass/Lighting/DirectLightingPass.h>
#include <Renderer/RenderPass/Environment/AtmospherePass.h>
#include <Renderer/RenderPass/Environment/VolumetricCloudPass.h>
#include <Renderer/RenderPass/Environment/SkyBackgroundPass.h>
#include <Renderer/RenderPass/Environment/SkyLightPass.h>
#include <Renderer/RenderPass/Lighting/IndirectLightingPass.h>
#include <Renderer/RenderPass/GSplat/GSplatPass.h>
#include <Renderer/RenderPass/TranslucentPass.h>
#include <Renderer/RenderPass/PostProcess/TAAPass.h>
#include <Renderer/RenderPass/SceneHistoryPass.h>
#include <Renderer/RenderPass/PostProcess/DownsamplePass.h>
#include <Renderer/RenderPass/PostProcess/AutoExposurePass.h>
#include <Renderer/RenderPass/PostProcess/BloomPass.h>
#include <Renderer/RenderPass/PostProcess/ColorGradingPass.h>
#include <Renderer/RenderPass/Output/PresentPass.h>
#include <Renderer/RenderPass/Output/PresentToRenderTargetPass.h>
#include <Renderer/RenderPass/Output/CopyToRenderTargetPass.h>
#include <Renderer/RenderPass/Visualization/VisualizationPass.h>
#include <Renderer/RenderPass/Lumen/GlobalDistanceFieldVisualizerPass.h>
#include <Renderer/RenderPass/Visualization/ScreenTraceVisualizerPass.h>
#include <Renderer/RenderPass/Visualization/ScreenProbeVisualizerPass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbePlacementPass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeTracePass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeImportanceSamplingPass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeFilteringPass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeIntegratePass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeShortRangeAOPass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeTemporalFilterPass.h>
#include <Renderer/RenderPass/Lumen/ScreenProbeDiffuseIndirectCompositePass.h>
#include <Renderer/RenderPass/Lumen/ReflectionGenerateRaysPass.h>
#include <Renderer/RenderPass/Lumen/ReflectionTracePass.h>
#include <Renderer/RenderPass/Lumen/ReflectionResolvePass.h>
#include <Renderer/RenderPass/Lumen/ReflectionDenoiserTemporalPass.h>
#include <Renderer/RenderPass/Lumen/ReflectionDenoiserSpatialPass.h>

namespace hyp
{
    struct PrepareData
    {
        uint32_t viewId;
    };

    void DeferredPipeline::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view,
        const RenderData& renderData,
        const CameraProxy& camera
    )
    {
        // 仅更新 set1 视图绑定，不开启渲染或计算通道。
        renderGraph.addTransferPass<PrepareData>(
            "Prepare"_hs,
            [&](rg::RenderGraph::Builder& builder, PrepareData& data)
            {
                builder.markSideEffect();
                data.viewId = view.getViewId();
            },
            [&rendererContext](rg::ExecuteContext& context, PrepareData& data)
            {
                rhi::CommandList& cmdList = context.getCommandList();
                auto& viewDataManager = rendererContext.getViewDataManager();
                const uint32_t viewDataDynamicOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);

                rhi::PipelineBindPoint bindPoints[] = {
                    rhi::PipelineBindPoint::Graphics,
                    rhi::PipelineBindPoint::Compute
                };
                for (auto bindPoint : bindPoints)
                {
                    cmdList.setBindGroup(
                        1,
                        bindPoint,
                        &rendererContext.getGlobalPipelineLayout(),
                        &viewDataManager.getBindGroup(),
                        { &viewDataDynamicOffset, 1 }
                    );
                }
            }
        );

        // 提前声明 GBuffer 与大气/天光捕获供后续调试或 Lumen 路径复用；未被消费的分支由 RenderGraph 自动裁剪。
        OpaquePass::addToRenderGraph(renderGraph, rendererContext, scene, view, renderData);
        auto& hzbSceneHistory = camera.getViewRenderState().getSceneHistory();
        HZBPass::publishHistory(renderGraph, rendererContext, view, hzbSceneHistory);
        VirtualGeometryRasterPass::addMainToRenderGraph(renderGraph, rendererContext, scene, view);
        HZBPass::addToRenderGraph(renderGraph, rendererContext, view, hzbSceneHistory);
        VirtualGeometryRasterPass::addPostToRenderGraph(renderGraph, rendererContext, scene, view);
        if (renderGraph.getBlackboard().get<rg::TextureHandle>("SceneHZBHistoryValid"_hs(view.getViewId())).isValid()
            && renderGraph.getBlackboard().get<rg::TextureHandle>("VGVBuffer"_hs(view.getViewId())).isValid())
            HZBPass::addToRenderGraph(renderGraph, rendererContext, view, hzbSceneHistory);
        VirtualGeometryResolvePass::addToRenderGraph(renderGraph, rendererContext, scene, view);

        if (!renderData.decalBatches->batches.empty())
        {
            DecalPass::addToRenderGraph(renderGraph, rendererContext, scene, view, renderData);
        }

        SkyBackgroundProxy* activeSkyBackground = scene.getActiveSkyBackgroundProxy();
        if (activeSkyBackground)
        {
            SkyBackgroundPass::addToRenderGraph(renderGraph, rendererContext, scene, view, *activeSkyBackground);
        }

        // DirectLightingPass 依赖此处产出的 TransmittanceLut。
        AtmosphereProxy* activeAtmosphere = scene.getActiveAtmosphereProxy();
        if (activeAtmosphere)
        {
            AtmosphereLutPass::addToRenderGraph(renderGraph, rendererContext, scene, view, *activeAtmosphere);
        }

        SkyLightProxy* activeSkyLight = scene.getActiveSkyLightProxy();
        if (activeSkyLight)
        {
            SkyLightPass::addToRenderGraph(
                renderGraph,
                rendererContext,
                scene,
                *activeSkyLight,
                activeAtmosphere,
                activeSkyBackground
            );
        }

        // ScreenTraceHitState 与 GDF 调试直接替换主光照链路；其余叠加调试模式需先完成正常延迟与 TAA 链路。
        const SceneVisualizeMode visualizeMode = scene.getSceneVisualizeMode();
        if (visualizeMode == SceneVisualizeMode::ScreenTraceHitState)
        {
            ScreenTraceVisualizerPass::addToRenderGraph(renderGraph, rendererContext, scene, view);
        }
        else if (visualizeMode != SceneVisualizeMode::None
            && visualizeMode != SceneVisualizeMode::ScreenTraceRadiance
            && visualizeMode != SceneVisualizeMode::ScreenProbePlacement
            && visualizeMode != SceneVisualizeMode::ScreenProbeRadiance
            && visualizeMode != SceneVisualizeMode::ScreenProbeIrradiance
            && visualizeMode != SceneVisualizeMode::ScreenProbeBRDFPDF
            && visualizeMode != SceneVisualizeMode::VirtualGeometryMeshlet
            && visualizeMode != SceneVisualizeMode::VirtualGeometryTriangle
            && visualizeMode != SceneVisualizeMode::VirtualGeometryLodError
            && scene.getLumenEnabled())
        {
            GlobalDistanceFieldVisualizerPass::addToRenderGraph(renderGraph, rendererContext, scene, view, camera);
        }
        else
        {
            PostProcessState& postProcess = camera.getPostProcessState();
            auto& cloudHistory = camera.getViewRenderState().getCloudHistory();
            auto& lumenHistory = camera.getViewRenderState().getLumenHistory();
            auto& sceneHistory = camera.getViewRenderState().getSceneHistory();

            if (postProcess.getPostProcessSettings().ambientOcclusion.enabled)
            {
                AOPass::addToRenderGraph(renderGraph, rendererContext, view, postProcess);
            }

            for (DirectionalLightProxy* directionalLight : scene.getDirectionalLightProxies())
            {
                if (!directionalLight->isVisible() || !directionalLight->isCastShadows())
                    continue;
                ShadowMaskPass::addToRenderGraph(renderGraph, rendererContext, scene, view, camera, *directionalLight);
            }

            DirectLightingPass::addToRenderGraph(renderGraph, rendererContext, scene, view, renderData, activeAtmosphere, camera);

            const bool screenProbeDebugTrace = visualizeMode == SceneVisualizeMode::ScreenProbeRadiance
                || visualizeMode == SceneVisualizeMode::ScreenProbeIrradiance;
            const bool lumenGIActive = scene.getLumenEnabled()
                && (visualizeMode == SceneVisualizeMode::None
                    || visualizeMode == SceneVisualizeMode::ScreenProbePlacement
                    || visualizeMode == SceneVisualizeMode::ScreenProbeBRDFPDF
                    || screenProbeDebugTrace);

            // Lumen GI 生效时由 Lumen 提供天光漫反射与镜面反射。
            if (activeSkyLight && !lumenGIActive)
            {
                IndirectLightingPass::addToRenderGraph(renderGraph, rendererContext, scene, view, *activeSkyLight, true);
            }

            if (lumenGIActive || screenProbeDebugTrace || visualizeMode == SceneVisualizeMode::ScreenProbePlacement
                || visualizeMode == SceneVisualizeMode::ScreenProbeBRDFPDF)
            {
                rg::ScopedDebugGroup lumenGroup(renderGraph, "Lumen"_hs);
                LumenSceneUpdateResult lumenUpdate;
                ScreenProbePlacementPass::addToRenderGraph(renderGraph, rendererContext, scene, view);
                // 与 Placement 同步运行，保证 ScreenProbeVisualizerPass 可直接绑定其输出 buffer。
                ScreenProbeImportanceSamplingPass::addToRenderGraph(renderGraph, rendererContext, scene, view, lumenHistory);
                if (lumenGIActive || screenProbeDebugTrace)
                {
                    if (scene.getLumenEnabled())
                    {
                        // true: 屏幕探针追踪需要 per-mesh MDF 图集。
                        lumenUpdate = LumenSceneUpdatePass::addToRenderGraph(renderGraph, rendererContext, scene, camera, true);
                    }
                    ScreenProbeTracePass::addToRenderGraph(renderGraph, rendererContext, scene, view, camera, sceneHistory, lumenUpdate);
                    ScreenProbeFilteringPass::addToRenderGraph(renderGraph, rendererContext, scene, view);
                    // 必须在 ScreenProbeFilteringPass 产出过滤辐射度之后写入历史。
                    ScreenProbeImportanceSamplingPass::addLightingHistoryCopyToRenderGraph(renderGraph, rendererContext, view, lumenHistory);
                }
                if (lumenGIActive)
                {
                    ScreenProbeShortRangeAOPass::addToRenderGraph(renderGraph, rendererContext, view);
                    ScreenProbeIntegratePass::addToRenderGraph(renderGraph, rendererContext, scene, view);
                    ScreenProbeTemporalFilterPass::addToRenderGraph(renderGraph, rendererContext, view, lumenHistory, sceneHistory);
                    ReflectionGenerateRaysPass::addToRenderGraph(renderGraph, rendererContext, view);
                    ReflectionTracePass::addToRenderGraph(renderGraph, rendererContext, scene, view, camera, sceneHistory, lumenUpdate);
                    ReflectionResolvePass::addToRenderGraph(renderGraph, rendererContext, view);
                    ReflectionDenoiserTemporalPass::addToRenderGraph(renderGraph, rendererContext, view, lumenHistory, sceneHistory);
                    ReflectionDenoiserSpatialPass::addToRenderGraph(renderGraph, rendererContext, view);
                    // 合成依赖上述反射降噪与探针积分结果。
                    ScreenProbeDiffuseIndirectCompositePass::addToRenderGraph(renderGraph, rendererContext, view);
                }
            }

            // 单缓冲深度必须等本帧所有历史深度读取完成后才能覆盖。
            SceneHistoryPass::addDepthCopyToRenderGraph(renderGraph, rendererContext, view, sceneHistory);

            // 大气散射乘法衰减需在所有光照写入 SceneColor 之后执行。
            if (activeAtmosphere)
            {
                AtmospherePass::addToRenderGraph(renderGraph, rendererContext, scene, view, *activeAtmosphere);
            }

            if (VolumetricCloudProxy* activeCloud = scene.getActiveVolumetricCloudProxy())
            {
                VolumetricCloudPass::addToRenderGraph(renderGraph, rendererContext, scene, view, *activeCloud, activeAtmosphere, cloudHistory);
            }

            if (!renderData.translucentBucket->empty())
            {
                TranslucentPass::addToRenderGraph(renderGraph, rendererContext, scene, view, renderData, activeSkyLight, activeAtmosphere);
            }

            {
                rg::ScopedDebugGroup postProcessGroup(renderGraph, "PostProcess"_hs);

                // 在 tonemap 前保留 HDR 色彩历史。
                const AntiAliasingSettings& antiAliasing = postProcess.getPostProcessSettings().antiAliasing;
                if (antiAliasing.enabled && antiAliasing.method == AntiAliasingMethod::TAA)
                {
                    TAAPass::addToRenderGraph(renderGraph, rendererContext, view, sceneHistory);
                }
                else
                {
                    SceneHistoryPass::addColorCopyToRenderGraph(renderGraph, rendererContext, view, sceneHistory);
                }

                // 为 AutoExposurePass 与 BloomPass 预生成半分辨率 SceneColorHalfRes；
                // 后两者关闭时 ColorGradingPass 会自动退回默认中性参数。
                DownsamplePass::addToRenderGraph(renderGraph, rendererContext, view);

                if (postProcess.getPostProcessSettings().exposure.enabled)
                {
                    AutoExposurePass::addToRenderGraph(renderGraph, rendererContext, scene, view, postProcess);
                }

                if (postProcess.getPostProcessSettings().bloom.enabled)
                {
                    BloomPass::addToRenderGraph(renderGraph, rendererContext, view, postProcess);
                }

                ColorGradingPass::addToRenderGraph(renderGraph, rendererContext, view, postProcess);
            }

            GSplatScene* gsplatScene = scene.getGSplatScene();
            if (gsplatScene && gsplatScene->getTotalSplatCount())
            {
                GSplatPass::addToRenderGraph(renderGraph, rendererContext, scene, view, *gsplatScene);
            }

            if (visualizeMode == SceneVisualizeMode::ScreenTraceRadiance)
            {
                ScreenTraceVisualizerPass::addToRenderGraph(renderGraph, rendererContext, scene, view);
            }
            else if (visualizeMode == SceneVisualizeMode::ScreenProbePlacement
                || visualizeMode == SceneVisualizeMode::ScreenProbeRadiance
                || visualizeMode == SceneVisualizeMode::ScreenProbeIrradiance
                || visualizeMode == SceneVisualizeMode::ScreenProbeBRDFPDF)
            {
                ScreenProbeVisualizerPass::addToRenderGraph(renderGraph, rendererContext, scene, view);
            }
            else
            {
                VirtualGeometryRasterPass::addDebugVisualizeToRenderGraph(renderGraph, rendererContext, scene, view);
            }
        }

        if (std::optional<HitTestRequest> hitTestRequest = camera.takeHitTestRequest())
        {
            HitTestPass::addToRenderGraph(renderGraph, rendererContext, scene, view, renderData, std::move(*hitTestRequest));
        }

        // 默认 RT 由 swapchain 的 PresentPass 消费。自定义 RT 可以直接呈现，
        // 或先呈现到瞬时纹理，再通过隔离的 CopyTexture pass 写入目标。

        if (view.getFinalRTName() == gDefaultRTName)
        {
            PresentPass::addToRenderGraph(renderGraph, rendererContext, view);
        }
        else if (view.getOutputRouting() == OutputRouting::Direct_Write)
        {
            // for Editor RenderTarget
            PresentToRenderTargetPass::addToRenderGraph(renderGraph, rendererContext, view);
            VisualizationPass::addToRenderGraph(renderGraph, rendererContext, scene, view, renderData, camera.getCustomVisualizationPass());
        }
        else if (view.getOutputRouting() == OutputRouting::Copy_Resolve)
        {
            // for Camera RenderTarget
            CopyToRenderTargetPass::addToRenderGraph(renderGraph, rendererContext, view);
        }
    }

    void CascadeShadowPipeline::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        std::span<const SceneView> views,
        std::span<const RenderData> renderData,
        const DirectionalLightProxy& directionalLight,
        const CameraProxy& camera
    )
    {
        size_t totalBucketCount = 0;
        for (auto& rd : renderData)
        {
            totalBucketCount += rd.shadowDepthBucket->size();
        }
        const VirtualGeometryManager* vgManager = scene.getVirtualGeometryManager();
        const bool hasVirtualGeometry = vgManager && vgManager->getInstanceCount() > 0 && vgManager->getInstanceSlotCount() > 0 && !vgManager->hasPendingUploads();
        if (!totalBucketCount && !hasVirtualGeometry)
            return;
        CascadeShadowDepthPass::addToRenderGraph(renderGraph, rendererContext, scene, views, renderData, directionalLight, camera);
    }

}
