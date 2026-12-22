#pragma once
#include <vector>

#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/SceneView.h>
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/CameraProxy.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class DeferredPipeline
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view,
            const RenderData& renderData,
            const CameraProxy& camera
        );
    };

    class CascadeShadowPipeline
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            std::span<const SceneView> views,
            std::span<const RenderData> renderData,
            const DirectionalLightProxy& directionalLight,
            const CameraProxy& camera
        );
    };
}
