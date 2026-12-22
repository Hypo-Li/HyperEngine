#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RenderData.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class DecalPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view,
            const RenderData& renderData
        );

    private:
        static rhi::Pipeline* createPipeline(
            RendererContext& rendererContext,
            MaterialProxy& material,
            VertexLayout vertexLayout,
            const rhi::BindGroupLayout& viewLayout
        );
    };
}
