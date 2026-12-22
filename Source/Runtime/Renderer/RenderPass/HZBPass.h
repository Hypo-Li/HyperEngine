#pragma once
#include <Renderer/RendererContext.h>
#include <Renderer/SceneView.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    // Builds a reusable reversed-Z depth hierarchy from SceneDepthD, R=Furthest(min)/
    // G=Closest(max) per texel. Mip 0 is half resolution; mip count is computed per frame
    // from the viewport size(getMipCount, 跟 UE SceneTextureReductions.cpp 的
    // floor(log2(max(W,H))) 同一个公式, 降到接近 1x1 为止, 不再固定层数), 全部 mip 通过
    // "SceneHZB" blackboard key 发布。
    class SceneHistory;

    class HZBPass
    {
    public:
        // SceneHZBHistoryValid is a valid texture handle only when history is usable.
        static void publishHistory(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneView& view,
            SceneHistory& sceneHistory
        );

        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneView& view,
            SceneHistory& sceneHistory
        );
    };
}
