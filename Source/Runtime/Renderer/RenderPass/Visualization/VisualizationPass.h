#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/RenderData.h>
#include <Renderer/RendererContext.h>
#include <Renderer/Visualization/VisualizationItems.h>
#include <Renderer/Visualization/VisualizationRenderData.h>
#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class VisualizationPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view,
            const RenderData& viewRenderData,
            const CustomVisualizationPass& customPass
        );
    };
}
