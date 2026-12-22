#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RendererContext.h>
#include <Renderer/ViewState/LumenHistory.h>
#include <Renderer/ViewState/SceneHistory.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    // 必须在 ScreenProbeIntegratePass 之后、ScreenProbeDiffuseIndirectCompositePass 之前调用。
    class ScreenProbeTemporalFilterPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneView& view,
            LumenHistory& lumenHistory,
            SceneHistory& sceneHistory
        );
    };
}
