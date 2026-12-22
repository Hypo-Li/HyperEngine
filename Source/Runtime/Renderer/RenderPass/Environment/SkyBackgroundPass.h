#pragma once
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/Environment/SkyBackgroundProxy.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class SkyBackgroundPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view,
            const SkyBackgroundProxy& skyBackground
        );

        static void addCaptureToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SkyBackgroundProxy& skyBackground,
            HString cubemapName,
            const rhi::TextureDesc& cubemapDesc
        );
    };
}
