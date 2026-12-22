#pragma once
#include <Renderer/RendererContext.h>
#include <Renderer/SceneView.h>
#include <Renderer/ViewState/SceneHistory.h>
#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class SceneHistoryPass
    {
    public:
        static void addDepthCopyToRenderGraph(rg::RenderGraph& renderGraph, RendererContext& rendererContext, const SceneView& view, SceneHistory& sceneHistory);
        static void addColorCopyToRenderGraph(rg::RenderGraph& renderGraph, RendererContext& rendererContext, const SceneView& view, SceneHistory& sceneHistory);
    };
}
