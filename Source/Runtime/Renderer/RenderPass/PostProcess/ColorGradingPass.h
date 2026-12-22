#pragma once
#include <Renderer/RendererContext.h>
#include <Renderer/SceneView.h>
#include <Renderer/PostProcess/PostProcessState.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class ColorGradingPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneView& view,
            PostProcessState& postProcess
        );

    private:
        static rg::TextureHandle addColorGradingLutPass(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            PostProcessState& postProcess
        );

        static void addColorGradingApplyPass(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneView& view,
            PostProcessState& postProcess
        );

        static rhi::Pipeline* createColorGradingApplyPipeline(
            RendererContext& rendererContext,
            ShaderVariant shaderVariant,
            const rhi::BindGroupLayout& bindGroupLayout
        );
    };
}
