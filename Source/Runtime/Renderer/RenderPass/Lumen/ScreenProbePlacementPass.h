#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    // Screen Probe Gather 的探针网格布点: 统一网格降采样(固定像素间距 + 共享时域抖动)+
    // 自适应探针分配(按插值权重覆盖不足自动补点), 见 Document/Lumen_ScreenProbeGather_Plan.md
    // M2、Shader/ScreenProbe/ScreenProbeCommon.slang 顶部的算法/偏差说明。只产出探针自身的
    // 深度/世界空间法线/世界空间速度图集、自适应探针屏幕坐标 buffer 和按实际探针数算好的
    // 间接 dispatch 参数, 不追踪、不采光——追踪(M3)接在这之后, 消费这里发布到 blackboard 的句柄。
    class ScreenProbePlacementPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view
        );
    };
}
