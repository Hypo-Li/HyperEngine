#pragma once
#include <Renderer/RendererContext.h>
#include <Renderer/SceneView.h>
#include <Renderer/ViewState/SceneHistory.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    // 时域抗锯齿 resolve，将结果写回 SceneColor 并更新色彩历史。
    class TAAPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneView& view,
            SceneHistory& sceneHistory
        );

    private:
        static rhi::Pipeline* createPipeline(
            RendererContext& rendererContext,
            ShaderVariant shaderVariant,
            const rhi::BindGroupLayout& bindGroupLayout
        );
    };
}
