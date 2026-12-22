#include <Renderer/SceneRenderer.h>
#include <Renderer/Proxy/Drawable/MeshRenderProxy.h>
#include <Renderer/RenderPipeline.h>
#include <Renderer/RenderPass/Globe/GlobeImageryPass.h>
#include <Renderer/RenderPass/VirtualGeometry/VirtualGeometryRasterPass.h>

#include <Core/Math/Math.h>

#include <cassert>
#include <execution>
#include <optional>
#include <ranges>

namespace hyp
{
    SceneRenderer::SceneRenderer(RendererContext& rendererContext) :
        mRendererContext(rendererContext)
    {
    }

    struct GlobalUploadData
    {
        SceneProxy* scene;
        // RenderTargets 需要初始化为 Sampled 布局
        std::vector<TextureProxy*> renderTargets;
        std::vector<const CameraProxy*> cameras;
        ViewDataManager* viewDataManager;
        std::vector<uint32_t> viewIds;
        std::vector<ViewData> viewDatas;
    };

    void SceneRenderer::render(SceneProxy& scene, std::span<const SceneViewGroup> sceneViewGroups, rg::RenderGraph& renderGraph)
    {
        size_t sceneViewCount = 0;
        for (auto& sceneViewGroup : sceneViewGroups)
            sceneViewCount += sceneViewGroup.getSceneViews().size();
        std::vector<RenderData> renderData(sceneViewCount);

        std::vector<const SceneView*> sceneViewPtrs;
        std::vector<VisualizationMask> visualizationMasks;
        sceneViewPtrs.reserve(sceneViewCount);
        visualizationMasks.reserve(sceneViewCount);
        for (auto& sceneViewGroup : sceneViewGroups)
        {
            VisualizationMask groupVisualizationMask;
            if (sceneViewGroup.getType() == SceneViewGroup::Type::Camera)
            {
                const CameraProxy* camera = sceneViewGroup.getViewSource<CameraViewSource>();
                if (camera)
                    groupVisualizationMask = camera->getVisualizationMask();
            }

            for (auto& sceneView : sceneViewGroup.getSceneViews())
            {
                sceneViewPtrs.push_back(&sceneView);
                visualizationMasks.push_back(groupVisualizationMask);
            }
        }

        FrameContext& frameContext = mRendererContext.getRenderBackend().getFrameContext();
        const bool timeCull = frameContext.isTimingCapture();
        if (timeCull)
            frameContext.getCullTimer().start();

#define USE_PARALLEL_CULL 1
#if USE_PARALLEL_CULL
        if (sceneViewCount > 4)
        {
            auto range = std::views::iota(size_t(0), sceneViewCount);
            // NOTE: GCC need link Intel TBB
            std::for_each(std::execution::par, range.begin(), range.end(),
                [&](size_t i)
                {
                    cull(scene, *sceneViewPtrs[i], renderData[i], visualizationMasks[i]);
                }
            );
        }
        else
#endif
        {
            for (size_t i = 0; i < sceneViewPtrs.size(); i++)
            {
                cull(scene, *sceneViewPtrs[i], renderData[i], visualizationMasks[i]);
            }
        }

        if (timeCull)
            frameContext.getCullTimer().stop();

        std::optional<ScopedTimer> graphBuildTimer;
        if (timeCull)
            graphBuildTimer.emplace(frameContext.getGraphBuildTimer());

        renderGraph.addTransferPass<GlobalUploadData>(
            "GlobalUpload"_hs,
            [&](rg::RenderGraph::Builder& builder, GlobalUploadData& data)
            {
                builder.markSideEffect();

                data.scene = &scene;
                scene.update();

                // collect renderTargetProxies and cameraProxies
                data.renderTargets.reserve(sceneViewGroups.size());
                data.cameras.reserve(sceneViewGroups.size());
                for (auto& sceneViewGroup : sceneViewGroups)
                {
                    if (sceneViewGroup.getType() != SceneViewGroup::Type::Camera)
                        continue;
                    const CameraProxy* cameraProxy = sceneViewGroup.getViewSource<CameraViewSource>();
                    if (!cameraProxy)
                        continue;
                    if (cameraProxy->getRenderTarget())
                        data.renderTargets.push_back(cameraProxy->getRenderTarget());
                    data.cameras.push_back(cameraProxy);
                }

                data.viewDataManager = &mRendererContext.getViewDataManager();
                data.viewIds.reserve(sceneViewCount);
                data.viewDatas.reserve(sceneViewCount);
                for (auto& sceneView : sceneViewPtrs)
                {
                    data.viewIds.emplace_back(sceneView->getViewId());
                    data.viewDatas.emplace_back(sceneView->makeViewData());
                }
            },
            [](rg::ExecuteContext& context, GlobalUploadData& data)
            {
                auto& cmdList = context.getCommandList();
                data.scene->prepare(cmdList);

                for (TextureProxy* renderTarget : data.renderTargets)
                {
                    renderTarget->prepare(cmdList);
                }

                for (const CameraProxy* cameraProxy : data.cameras)
                {
                    PostProcessState& postProcess = cameraProxy->getPostProcessState();
                    auto& cloudHistory = cameraProxy->getViewRenderState().getCloudHistory();
                    auto& lumenHistory = cameraProxy->getViewRenderState().getLumenHistory();
                    auto& sceneHistory = cameraProxy->getViewRenderState().getSceneHistory();
                    postProcess.prepareColorGradingLut(cmdList);
                    postProcess.prepareAutoExposureData(cmdList);
                    postProcess.prepareExposureCompensationCurve(cmdList);
                    sceneHistory.prepareSceneColorHistory(cmdList);
                    cloudHistory.prepareCloudColorHistory(cmdList);
                    cloudHistory.prepareCloudDepthHistory(cmdList);
                    postProcess.prepareAOHistory(cmdList);
                    sceneHistory.prepareSceneDepthHistory(cmdList);
                    sceneHistory.prepareSceneHZBHistory(cmdList);
                    lumenHistory.prepareDiffuseIndirectHistory(cmdList);
                    lumenHistory.prepareShortRangeAOHistory(cmdList);
                    lumenHistory.prepareRoughSpecularIndirectHistory(cmdList);
                    lumenHistory.prepareScreenProbeLightingHistory(cmdList);
                    lumenHistory.prepareReflectionHistory(cmdList);
                }

                data.viewDataManager->updateViewData(cmdList, data.viewIds, data.viewDatas);
            }
        );

        GlobeManager* globeManager = scene.getGlobeManager();
        if (globeManager && globeManager->hasLayerWork())
            GlobeImageryPass::addToRenderGraph(renderGraph, mRendererContext, *globeManager, scene.getSceneId());

        size_t renderDataIndex = 0;
        for (auto& sceneViewGroup : sceneViewGroups)
        {
            switch (sceneViewGroup.getType())
            {
            case SceneViewGroup::Type::Camera:
            {
                auto viewSource = sceneViewGroup.getViewSource<CameraViewSource>();
                DeferredPipeline::addToRenderGraph(
                    renderGraph,
                    mRendererContext,
                    scene,
                    sceneViewGroup.getSceneViews()[0],
                    renderData[renderDataIndex],
                    *viewSource
                );
                ++renderDataIndex;
                break;
            }
            case SceneViewGroup::Type::Cascade_Shadow:
            {
                auto sceneViews = sceneViewGroup.getSceneViews();
                auto viewSource = sceneViewGroup.getViewSource<CascadeShadowViewSource>();
                CascadeShadowPipeline::addToRenderGraph(
                    renderGraph,
                    mRendererContext,
                    scene,
                    sceneViews,
                    { &renderData[renderDataIndex], sceneViews.size() },
                    *viewSource.directionalLight,
                    *viewSource.camera
                );
                renderDataIndex += sceneViews.size();
                break;
            }
            default:
                break;
            }
        }

        VirtualGeometryRasterPass::addStreamingReadbackToRenderGraph(renderGraph, mRendererContext, scene);
    }

    uint64_t SceneRenderer::makeOpaqueSortKey(
        uint32_t materialId,
        uint32_t vertexLayoutId,
        uint32_t geometryId,
        uint32_t sectionIndex,
        bool receiveDecals,
        float distance,
        float maxDistance
    )
    {
        uint64_t sortKey = 0;
        sortKey |= (static_cast<uint64_t>(materialId) & 0xFFFFF) << 44;     // 20 bit
        sortKey |= (static_cast<uint64_t>(vertexLayoutId) & 0xFF) << 36;    // 8 bit
        sortKey |= (static_cast<uint64_t>(geometryId) & 0xFFFFF) << 16;     // 20 bit
        sortKey |= (static_cast<uint64_t>(sectionIndex) & 0xF) << 12;       // 4 bit
        sortKey |= static_cast<uint64_t>(receiveDecals ? 1 : 0) << 11;      // 1 bit
        sortKey |= static_cast<uint64_t>((std::min(distance, maxDistance) / maxDistance) * 2048) & 0x7FF; // 11 bit
        return sortKey;
    }

    uint64_t SceneRenderer::makeTranslucentSortKey(
        int8_t sortOrder,
        float distance,
        uint32_t materialId,
        uint32_t geometryId
    )
    {
        uint64_t sortKey = 0;
        sortKey |= (static_cast<uint64_t>(sortOrder) + 128) << 56;
        uint32_t invDistBits = 0xFFFFFFFFu - std::bit_cast<uint32_t>(distance);
        sortKey |= static_cast<uint64_t>(invDistBits) << 24;
        sortKey |= (static_cast<uint64_t>(materialId) & 0xFFF) << 12;
        sortKey |= (static_cast<uint64_t>(geometryId) & 0xFFF);

        return sortKey;
    }

    uint64_t SceneRenderer::makeDecalSortKey(
        int8_t sortOrder,
        uint32_t materialId
    )
    {
        uint64_t sortKey = 0;
        sortKey |= (static_cast<uint64_t>(sortOrder) + 128) << 56;
        sortKey |= static_cast<uint64_t>(materialId) & 0xFFFFF;
        return sortKey;
    }

    uint64_t SceneRenderer::makeDepthOnlySortKey(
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
    )
    {
        uint64_t sortKey = 0;
        bool isStaticOpaque = (blendMode == BlendMode::Opaque &&
            vertexLayoutType == VertexLayoutType::Static_Mesh &&
            !hasVertexPositionOffset);
        sortKey |= static_cast<uint64_t>(isStaticOpaque ? 0 : 1) << 63;     // 1 bit
        sortKey |= (static_cast<uint64_t>(vertexLayoutId) & 0xFF) << 55;    // 8 bit
        materialId = isStaticOpaque ? 0 : materialId;
        sortKey |= (static_cast<uint64_t>(materialId) & 0xFFFFF) << 35;     // 20 bit
        sortKey |= (static_cast<uint64_t>(geometryId) & 0xFFFFF) << 15;     // 20 bit
        sortKey |= (static_cast<uint64_t>(sectionIndex) & 0xF) << 11;       // 4 bit
        // Shared depth/shadow pipelines for static opaque meshes still differ by culling state;
        // keep compatible items adjacent before the distance tie-breaker.
        sortKey |= static_cast<uint64_t>(isStaticOpaque && doubleSided ? 1 : 0) << 10; // 1 bit
        sortKey |= static_cast<uint64_t>((std::min(distance, maxDistance) / maxDistance) * 1023.0f) & 0x3FF; // 10 bit
        return sortKey;
    }

    void SceneRenderer::cull(const SceneProxy& scene, const SceneView& sceneView, RenderData& renderData, const VisualizationMask& visualizationMask)
    {
        auto& renderTagRegistry = mRendererContext.getRenderBackend().getRenderTagRegistry();
        uint32_t viewMask = sceneView.getRenderMask();
        const CullingFrustum& frustum = sceneView.getFrustum();
        auto cullDrawable = [&](const DrawableProxy* drawableProxy, bool screenSizeCullable)
        {
            uint32_t layerMask = drawableProxy->getLayerMask();
            if (!drawableProxy->isVisible() || !(sceneView.getCullingMask() & layerMask))
                return;

            if (!frustum.contains(drawableProxy->getBoundingSphere()))
                return;

            if (!frustum.contains(drawableProxy->getBoundingBox()))
                return;

            if (screenSizeCullable && sceneView.isScreenSizeCulled(drawableProxy->getBoundingSphere()))
                return;

            uint32_t drawableMask = drawableProxy->getRenderMask();
            int8_t sortOrder = drawableProxy->getSortOrder();

            double3 meshWorldPos = drawableProxy->getBoundingSphere().getCenter();
            double3 cameraWorldPos = sceneView.getCameraOrigin();
            double3 distanceVec = meshWorldPos - cameraWorldPos;
            float distanceSqr = static_cast<float>(glm::dot(distanceVec, distanceVec));
            // Drawable 内部根据 View 在内部查询合适的 LOD, 并返回对应的 DrawItem
            for (const auto& drawItem : drawableProxy->getDrawItems(sceneView))
            {
                uint32_t materialMask = drawItem.material->getRenderMask();
                uint32_t combinedMask = (materialMask & drawableMask) & viewMask;
                const bool inPreDepth = combinedMask & renderTagRegistry.getBuiltinDepthOnlyMask();
                const bool inOpaque = combinedMask & renderTagRegistry.getBuiltinOpaqueMask();
                const bool inTranslucent = !inOpaque && (combinedMask & renderTagRegistry.getBuiltinTranslucentMask());
                const bool inShadowDepth = combinedMask & renderTagRegistry.getBuiltinShadowDepthMask();
                const bool inDecal = combinedMask & renderTagRegistry.getBuiltinDecalMask();
                if (!inPreDepth && !inOpaque && !inTranslucent && !inShadowDepth && !inDecal)
                    continue;

                const uint32_t itemIndex = static_cast<uint32_t>(renderData.drawItems->size());
                renderData.drawItems->push_back(drawItem);

                const auto& attributes = drawItem.material->getAttributes();
                BlendMode blendMode = attributes.blendMode;
                bool hasVertexPositionOffset = attributes.hasVertexPositionOffset;
                bool doubleSided = attributes.doubleSided;
                uint32_t materialId = drawItem.material->getId();
                uint32_t vertexLayoutId = drawItem.getVertexLayout().getId();
                VertexLayoutType vertexLayoutType = drawItem.getVertexLayout().getType();
                uint32_t geometryId = drawItem.getGeometryId();
                uint32_t sectionIndex = drawItem.sectionIndex;

                static constexpr float kMaxDistanceSqr = 1000.0f * 1000.0f;

                if (inPreDepth)
                {
                    uint64_t preDepthSortKey = makeDepthOnlySortKey(blendMode, hasVertexPositionOffset, vertexLayoutType, materialId, vertexLayoutId, geometryId, sectionIndex, doubleSided, distanceSqr, kMaxDistanceSqr);
                    renderData.preDepthBucket->push_back({ preDepthSortKey, itemIndex });
                }

                if (inOpaque)
                {
                    uint64_t opaqueSortKey = makeOpaqueSortKey(materialId, vertexLayoutId, geometryId, sectionIndex, drawItem.receiveDecals, distanceSqr, kMaxDistanceSqr);
                    renderData.opaqueBucket->push_back({ opaqueSortKey, itemIndex });
                }
                else if (inTranslucent)
                {
                    uint64_t translucentSortKey = makeTranslucentSortKey(sortOrder, distanceSqr, materialId, geometryId);
                    renderData.translucentBucket->push_back({ translucentSortKey, itemIndex });
                }

                if (inShadowDepth)
                {
                    uint64_t shadowDepthSortKey = makeDepthOnlySortKey(blendMode, hasVertexPositionOffset, vertexLayoutType, materialId, vertexLayoutId, geometryId, sectionIndex, doubleSided, distanceSqr, kMaxDistanceSqr);
                    renderData.shadowDepthBucket->push_back({ shadowDepthSortKey, itemIndex });
                }

                if (inDecal)
                {
                    uint64_t decalSortKey = makeDecalSortKey(sortOrder, materialId);
                    renderData.decalBucket->push_back({ decalSortKey, itemIndex });
                }
            }
        };

        scene.forEachMeshRenderProxy([&](MeshRenderProxy* meshRenderProxy)
        {
            cullDrawable(meshRenderProxy, true);
        });

        for (QuadRenderProxy* quadRenderProxy : scene.getQuadRenderProxies())
            cullDrawable(quadRenderProxy, false);

        for (DecalRenderProxy* decalRenderProxy : scene.getDecalRenderProxies())
            cullDrawable(decalRenderProxy, false);

        for (GlobeRenderProxy* globeRenderProxy : scene.getGlobeRenderProxies())
            cullDrawable(globeRenderProxy, false);

        for (LocalLightProxy* localLightProxy : scene.getLocalLightProxies())
        {
            if (!localLightProxy->isVisible())
                continue;

            Sphered boundingSphere(localLightProxy->getPosition(), static_cast<double>(localLightProxy->getAttenuationRadius()));
            if (frustum.contains(boundingSphere))
            {
                renderData.localLights->push_back(localLightProxy);
            }
        }

        if (visualizationMask.any())
            cullVisualization(scene, sceneView, renderData, visualizationMask);

        if (!renderData.preDepthBucket->empty())
            std::sort(renderData.preDepthBucket->begin(), renderData.preDepthBucket->end());

        if (!renderData.opaqueBucket->empty())
            std::sort(renderData.opaqueBucket->begin(), renderData.opaqueBucket->end());

        if (!renderData.translucentBucket->empty())
            std::sort(renderData.translucentBucket->begin(), renderData.translucentBucket->end());

        if (!renderData.shadowDepthBucket->empty())
            std::sort(renderData.shadowDepthBucket->begin(), renderData.shadowDepthBucket->end());

        if (!renderData.decalBucket->empty())
            std::sort(renderData.decalBucket->begin(), renderData.decalBucket->end());

        buildDrawBatches(*renderData.drawItems, *renderData.opaqueBucket, *renderData.opaqueBatches);
        buildDrawBatches(*renderData.drawItems, *renderData.shadowDepthBucket, *renderData.shadowDepthBatches, true);
        buildDrawBatches(*renderData.drawItems, *renderData.decalBucket, *renderData.decalBatches);
    }

    namespace
    {
        // 图标是恒定像素大小, 包围球按到相机的距离比例放宽, 避免图标中心刚出视锥边缘就被整个剔除
        constexpr double kVisualizationIconBoundsPaddingPerDistance = 0.05;

        template <typename Item, typename Place>
        void appendPlacedVisualization(const std::vector<Item>& source, std::vector<Item>& destination, Place&& place)
        {
            destination.reserve(destination.size() + source.size());
            for (const Item& item : source)
            {
                Item placed = item;
                place(placed);
                destination.push_back(std::move(placed));
            }
        }
    }

    void SceneRenderer::cullVisualization(const SceneProxy& scene, const SceneView& sceneView, RenderData& renderData, const VisualizationMask& visualizationMask)
    {
        const CullingFrustum& frustum = sceneView.getFrustum();
        const double3& cameraOrigin = sceneView.getCameraOrigin();
        VisualizationItems& items = *renderData.visualizationItems;

        for (const VisualizationProxy* proxy : scene.getVisualizationProxies())
        {
            if (!proxy->isVisible())
                continue;

            double distance = Math::length(proxy->getWorldBoundsCenter() - cameraOrigin);
            double radius = proxy->getWorldBoundsRadius() + distance * kVisualizationIconBoundsPaddingPerDistance;
            if (!frustum.contains(Sphered(proxy->getWorldBoundsCenter(), radius)))
                continue;

            const double4x4& world = proxy->getWorldMatrix();

            auto appendIcon = [&](VisualizationIcon icon, const Guid& owner)
            {
                icon.position = double3(world * double4(icon.position, 1.0));
                icon.owner = owner;
                items.icons.push_back(icon);
            };

            const VisualizationSlot* representative = proxy->getRepresentative(visualizationMask);
            if (representative && !representative->hasOwnVisual)
                appendIcon(representative->icon, representative->component);

            for (const VisualizationSlot& slot : proxy->getSlots())
            {
                if (!visualizationMask.test(slot.visualizerIndex) || slot.detailItems.empty())
                    continue;

                const VisualizationItems& source = slot.detailItems;

                appendPlacedVisualization(source.points, items.points, [&](VisualizationPoint& point)
                {
                    point.position = double3(world * double4(point.position, 1.0));
                    point.owner = slot.component;
                });

                appendPlacedVisualization(source.lines, items.lines, [&](VisualizationLine& line)
                {
                    line.start = double3(world * double4(line.start, 1.0));
                    line.end = double3(world * double4(line.end, 1.0));
                    line.owner = slot.component;
                });

                auto placeTransform = [&](auto& item)
                {
                    item.transform = world * item.transform;
                    item.owner = slot.component;
                };
                appendPlacedVisualization(source.wireframeBoxes, items.wireframeBoxes, placeTransform);
                appendPlacedVisualization(source.wireframeSpheres, items.wireframeSpheres, placeTransform);
                appendPlacedVisualization(source.wireframeCapsules, items.wireframeCapsules, placeTransform);
                appendPlacedVisualization(source.wireframeCylinders, items.wireframeCylinders, placeTransform);
                appendPlacedVisualization(source.wireframeSphericalCones, items.wireframeSphericalCones, placeTransform);
                appendPlacedVisualization(source.wireframeGeometries, items.wireframeGeometries, placeTransform);
            }
        }
    }

    void SceneRenderer::buildDrawBatches(const DrawItemList& drawItems, const DrawItemBucket& bucket, DrawBatchList& outBatchList, bool geometryOnly)
    {
        outBatchList.batches.reserve(bucket.size());
        outBatchList.instanceIndices.reserve(bucket.size() * 2);

        const DrawItem* prevDrawItem = nullptr;
        for (const DrawItemEntry& entry : bucket)
        {
            const DrawItem& drawItem = drawItems[entry.itemIndex];

            bool materialsCompatible = prevDrawItem && drawItem.material == prevDrawItem->material;
            if (prevDrawItem && !materialsCompatible && geometryOnly && drawItem.vertexLayout.getType() == VertexLayoutType::Static_Mesh)
            {
                const auto attributes = drawItem.material->getAttributes();
                const auto prevAttributes = prevDrawItem->material->getAttributes();
                materialsCompatible = attributes.blendMode == BlendMode::Opaque && !attributes.hasVertexPositionOffset &&
                    prevAttributes.blendMode == BlendMode::Opaque && !prevAttributes.hasVertexPositionOffset &&
                    attributes.doubleSided == prevAttributes.doubleSided;
            }
            bool canInstance = prevDrawItem && materialsCompatible &&
                drawItem.hasSameGeometry(*prevDrawItem) &&
                (drawItem.sectionIndex == prevDrawItem->sectionIndex) &&
                (geometryOnly || drawItem.receiveDecals == prevDrawItem->receiveDecals);
            if (!canInstance)
            {
                outBatchList.batches.push_back(DrawBatch{ entry.itemIndex, 0, static_cast<uint32_t>(outBatchList.instanceIndices.size() / 2) });
                prevDrawItem = &drawItem;
            }

            outBatchList.batches.back().instanceCount += drawItem.getInstanceCount();
            drawItem.appendInstanceWords(outBatchList.instanceIndices);
        }
    }

}
