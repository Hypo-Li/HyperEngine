#pragma once
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/SceneView.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class CloudHistory;
    class VolumetricCloudPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view,
            const VolumetricCloudProxy& cloud,
            const AtmosphereProxy* atmosphere,
            CloudHistory& cloudHistory
        );
    };
}
