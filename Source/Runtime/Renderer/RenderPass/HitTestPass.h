#pragma once
#include <Renderer/HitTest.h>
#include <Renderer/RenderData.h>
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/SceneView.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class HitTestPass
    {
    public:
        // 不透明先画并写深度, 半透明按桶里的顺序后画、只测试不写深度, 同一个像素上最后画的赢
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view,
            const RenderData& renderData,
            HitTestRequest&& request
        );
    };
}
