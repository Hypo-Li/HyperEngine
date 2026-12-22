#pragma once
#include <Renderer/RenderPass/VirtualGeometry/VirtualGeometryRasterPass.h>

namespace hyp
{
    class VirtualGeometryResolvePass
    {
    public:
        static void addToRenderGraph(rg::RenderGraph& renderGraph, RendererContext& rendererContext, const SceneProxy& scene, const SceneView& view);
    };
}
