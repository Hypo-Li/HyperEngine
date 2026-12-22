#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/Proxy/Environment/SkyLightProxy.h>
#include <Renderer/Proxy/Environment/AtmosphereProxy.h>
#include <Renderer/RenderData.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class TranslucentPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view,
            const RenderData& renderData,
            SkyLightProxy* activeSkyLight,
            const AtmosphereProxy* atmosphere
        );

    private:
        static rhi::Pipeline* createPipeline(
            RendererContext& rendererContext,
            MaterialProxy& material,
            HString renderTag,
            VertexLayout vertexLayout,
            const rhi::BindGroupLayout& viewLayout
        );
    };
}
