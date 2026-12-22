#pragma once
#include <Renderer/Globe/GlobeManager.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class GlobeImageryPass
    {
    public:
        // 顺序为: 源数组 mip, 墨卡托重投影到目标数组 mip 0, 目标数组 mip
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            GlobeManager& globeManager,
            uint32_t sceneId
        );
    };
}
