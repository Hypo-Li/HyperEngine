#include <Renderer/RenderPass/Output/PresentPass.h>
#include <Renderer/RenderPass/CopyTexturePass.h>

namespace hyp
{
    void PresentPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view
    )
    {
        const rg::TextureHandle sceneColor =
            renderGraph.getBlackboard().get<rg::TextureHandle>("SceneColor"_hs(view.getViewId()));
        CopyTexturePass::addPresentToRenderGraph(renderGraph, rendererContext, sceneColor, view);
    }
}
