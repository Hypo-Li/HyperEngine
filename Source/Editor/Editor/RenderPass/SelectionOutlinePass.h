#pragma once
#include <Core/Common/Guid.h>
#include <unordered_set>

namespace hyp
{
    class RendererContext;
    class SceneProxy;
    class SceneView;
    struct RenderData;
    namespace rg { class RenderGraph; }
}

namespace hyp::ed
{
    class SelectionOutlinePass
    {
    public:
        static void addToRenderGraph(rg::RenderGraph& graph, RendererContext& renderer,
            const SceneProxy& scene, const SceneView& view, const RenderData& renderData,
            const std::unordered_set<Guid>& owners);
    };
}
