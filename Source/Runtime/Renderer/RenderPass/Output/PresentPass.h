#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class PresentPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneView& view
        );
    };
}
