#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RenderData.h>
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/Light/DirectionalLightProxy.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class CascadeShadowDepthPass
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

    private:
        static rhi::Pipeline* createPipeline(
            RendererContext& rendererContext,
            MaterialProxy& material,
            HString renderTag,
            VertexLayout vertexLayout
        );
    };
}
