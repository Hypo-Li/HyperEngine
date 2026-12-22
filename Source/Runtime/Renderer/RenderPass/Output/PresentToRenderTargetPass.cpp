#include <Renderer/RenderPass/Output/PresentToRenderTargetPass.h>
#include <Renderer/RenderPass/CopyTexturePass.h>

namespace hyp
{
    void PresentToRenderTargetPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view
    )
    {
        auto& blackboard = renderGraph.getBlackboard();
        const rg::TextureHandle sceneColor =
            blackboard.get<rg::TextureHandle>("SceneColor"_hs(view.getViewId()));
        const rg::TextureHandle dst =
            blackboard.get<rg::TextureHandle>(view.getFinalRTName());

        CopyTextureDesc desc;
        desc.src = sceneColor;
        desc.dst = dst;
        desc.view = &view;
        desc.viewport = view.getViewport();
        desc.loadOp = rhi::AttachmentLoadOp::Clear;
        desc.mode = CopyTextureMode::GraphicsColor;
        desc.passName = "PresentToRenderTarget"_hs;

        const rg::TextureHandle written = CopyTexturePass::addToRenderGraph(renderGraph, rendererContext, desc);
        blackboard.put(view.getFinalRTName(), written);
    }
}
