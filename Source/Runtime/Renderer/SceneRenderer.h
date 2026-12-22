#pragma once
#include <Core/Common/Api.h>
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/SceneProxy.h>

namespace hyp
{
    class HYP_API SceneRenderer
    {
    public:
        SceneRenderer(RendererContext& rendererContext);

        void render(SceneProxy& scene, std::span<const SceneViewGroup> sceneViewGroups, rg::RenderGraph& renderGraph);

    private:
        static uint64_t makeOpaqueSortKey(
            uint32_t materialId,
            uint32_t vertexLayoutId,
            uint32_t geometryId,
            uint32_t sectionIndex,
            bool receiveDecals,
            float distance,
            float maxDistance
        );

        static uint64_t makeTranslucentSortKey(
            int8_t sortOrder,
            float distance,
            uint32_t materialId,
            uint32_t geometryId
        );

        static uint64_t makeDecalSortKey(
            int8_t sortOrder,
            uint32_t materialId
        );

        static uint64_t makeDepthOnlySortKey(
            BlendMode blendMode,
            bool hasVertexPositionOffset,
            VertexLayoutType vertexLayoutType,
            uint32_t materialId,
            uint32_t vertexLayoutId,
            uint32_t geometryId,
            uint32_t sectionIndex,
            bool doubleSided,
            float distance,
            float maxDistance
        );

        static void buildDrawBatches(const DrawItemList& drawItems, const DrawItemBucket& bucket, DrawBatchList& outBatchList, bool geometryOnly = false);

        void cull(const SceneProxy& scene, const SceneView& sceneView, RenderData& renderData, const VisualizationMask& visualizationMask);

        static void cullVisualization(const SceneProxy& scene, const SceneView& sceneView, RenderData& renderData, const VisualizationMask& visualizationMask);

    private:
        RendererContext& mRendererContext;
    };
}
