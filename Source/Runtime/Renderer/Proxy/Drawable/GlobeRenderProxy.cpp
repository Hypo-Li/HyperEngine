#include <Renderer/Proxy/Drawable/GlobeRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/SceneView.h>

#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/Shader/RenderTagRegistry.h>

#include <Core/Common/LogSystem.h>

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>

namespace hyp
{
    GlobeRenderProxy::GlobeRenderProxy(SceneProxy& sceneProxy, const Desc& desc) :
        DrawableProxy(sceneProxy, desc.drawable),
        mGlobeManager(sceneProxy.getOrCreateGlobeManager()),
        mMaterial(desc.material),
        mGeometry(desc.geometry),
        mSettings(desc.selector),
        mElevationExaggeration(desc.elevationExaggeration),
        mImageryOpacity(desc.imageryOpacity),
        mWorldMatrix(desc.drawable.instance.worldMatrix)
    {
        const RenderTagRegistry& renderTagRegistry = getRenderBackend().getRenderTagRegistry();
        setRenderMask(renderTagRegistry.getBuiltinOpaqueMask() | renderTagRegistry.getBuiltinTranslucentMask());
        sceneProxy.registerElement(this);
        for (uint32_t index = 0; index < kMaxGlobeImageryLayers; ++index)
            setImagery(index, desc.imagery[index]);
        setElevation(desc.elevation);
    }

    GlobeRenderProxy::~GlobeRenderProxy() noexcept
    {
        getSceneProxy().unregisterElement(this);
    }

    void GlobeRenderProxy::setMaterial(MaterialProxy* material) noexcept
    {
        mMaterial = material;
    }

    void GlobeRenderProxy::setWorldMatrix(const double4x4& worldMatrix) noexcept
    {
        mWorldMatrix = worldMatrix;
        updateInstanceTransform(worldMatrix);
    }

    void GlobeRenderProxy::setImagery(uint32_t index, GlobeLayerSource source)
    {
        mGlobeManager.setImagerySource(index, std::move(source));
    }

    void GlobeRenderProxy::setElevation(GlobeLayerSource source)
    {
        mGlobeManager.setElevationSource(std::move(source));
    }

    void GlobeRenderProxy::queryElevations(std::span<const double2> lonLatDeg, std::vector<GlobeElevationSample>& samples)
    {
        mGlobeManager.queryElevations(lonLatDeg, samples);
        for (GlobeElevationSample& sample : samples)
            sample.elevation *= mElevationExaggeration;
    }

    std::span<const DrawItem> GlobeRenderProxy::getDrawItems(const SceneView& view) const noexcept
    {
        if (!mMaterial || !mGeometry)
            return {};

        if (!(view.getRenderMask() & getRenderMask()))
            return {};

        // 每个视图在 GlobeManager 里占一个槽位(0 到 kMaxViews - 1): 既是 mViewStates 的下标,
        // 也决定这个视图的瓦片记录写在 GPU 缓冲的哪一段(槽位 × kGlobeTilesPerView 起)。
        // 同一帧里超过 kMaxViews 个视图要画地球时, 多出来的视图拿到无效槽位, 不画地球。
        const uint32_t slot = mGlobeManager.acquireViewSlot(view.getViewId());
        if (slot == GlobeManager::kInvalidViewSlot)
            return {};

        ViewState& state = mViewStates[slot];

        // ---- 第 1 步: 准备选择器的参数 ----
        // 一个视图最多能画的瓦片数受 GPU 缓冲里每个视图的记录段长度限制(kGlobeTilesPerView)。
        // elevationMargin 是"地形可能比椭球面高出多少米": 选择器做视锥和地平线剔除时, 瓦片包围球要加上它,
        // 否则抬高后的山峰会被错误地剔除; 夸张系数越大, 这个余量也要成比例放大。
        GlobeTileSelectorSettings settings = mSettings;
        settings.maxVisibleTiles = std::min(settings.maxVisibleTiles, GlobeManager::kGlobeTilesPerView);
        settings.elevationMargin *= std::max(1.0f, std::abs(mElevationExaggeration));

        // 选择器只关心影像缓存里有什么数据(高程数据不参与选择): 它要知道一块瓦片可能存在吗(不存在就不再往下细分)、
        // 自己已驻留吗、有驻留的后代吗(数据未到时用后代顶替)、以及纹素尺度(墨卡托数据在高纬度被拉伸)。
        // 这个回调只是把缓存的查询函数包一层, 让选择器不必依赖缓存类。
        // slotBudget: 影像缓存扣掉永不淘汰的钉住槽位后剩下的槽位数, 选择结果的槽位成本不能超过它, 否则缓存装不下。
        GlobeTileCache* cache = mGlobeManager.getImageryCache(0);
        GlobeTileAvailabilityQuery availabilityQuery;
        if (cache)
        {
            settings.slotBudget = cache->getSlotCount() - static_cast<uint32_t>(cache->getPinnedCoords().size());
            availabilityQuery = [cache](const GlobeTileCoord& key) { return cache->queryAvailability(key); };
        }

        // ---- 第 2 步: 输入没变就沿用上一帧 ----
        // 把影响选择结果的所有输入收成一个指纹。指纹和上一帧一致、并且所有图层都没有待处理的下载(没有要请求的瓦片、
        // 没有在途的加载、没有等待重试的失败)时, 选择和绑定的结果不会变: 只需要重新标记这些槽位本帧在用, 避免被淘汰,
        // 然后直接返回上一帧的 DrawItem。瓦片记录也不用重新生成, 除非这个槽位在 GPU 缓冲里的内容被别的视图覆盖过。
        const float4x4& projection = view.getViewToClipUnjittered();

        ViewState::Fingerprint fingerprint;
        fingerprint.cameraPosition = view.getCameraOrigin();
        fingerprint.worldToViewRotation = view.getWorldToViewRotation();
        fingerprint.viewToClip = projection;
        fingerprint.viewport = view.getViewport();
        fingerprint.worldMatrix = mWorldMatrix;
        fingerprint.settings = settings;
        fingerprint.elevationExaggeration = mElevationExaggeration;
        fingerprint.imageryOpacity = mImageryOpacity;
        fingerprint.instanceIndex = getInstanceIndex();
        fingerprint.dataVersion = mGlobeManager.getDataVersion();
        fingerprint.occupiedSignature = mGlobeManager.getImageryOccupiedSignature();

        if (state.fingerprintValid && state.fingerprint == fingerprint && mGlobeManager.isIdle())
        {
            for (uint32_t index = 0; index < kMaxGlobeImageryLayers; ++index)
            {
                if (GlobeTileCache* layerCache = mGlobeManager.getImageryCache(index))
                {
                    for (size_t i = 0; i < state.imagery[index].size(); ++i)
                        layerCache->keep(state.imagery[index][i], state.selection.tiles[i]);
                }
            }
            if (GlobeTileCache* elevationCache = mGlobeManager.getElevationCache())
            {
                for (size_t i = 0; i < state.elevation.size(); ++i)
                    elevationCache->keep(state.elevation[i], state.selection.tiles[i]);
            }

            if (cache)
                mGlobeManager.addImageryOccupied(state.selection.occupiedTiles);
            if (state.selection.tiles.empty())
                return {};

            if (mGlobeManager.getViewRecordsSerial(slot) != state.recordsSerial)
            {
                mGlobeManager.setViewTiles(slot, state.selection.tiles, state.imagery, mImageryOpacity, state.elevation, mWorldMatrix, getInstanceIndex(), mElevationExaggeration);
                state.recordsSerial = mGlobeManager.getViewRecordsSerial(slot);
            }
            state.drawItem.material = mMaterial;
            state.drawItem.geometry = mGeometry;
            return { &state.drawItem, 1 };
        }

        // ---- 第 3 步: 把相机信息整理给选择器 ----
        // projectionScaleY 是投影矩阵的纵向缩放(1 / tan(fov / 2)), 与视口高度一起用来把"米"换算成"屏幕像素";
        // projection[2][3] 在透视投影下不为 0, 以此区分透视和正交。用的是无抖动(unjittered)的投影, 避免 TAA 抖动影响选择结果。
        GlobeTileSelectionView selectionView;
        selectionView.cameraPosition = view.getCameraOrigin();
        selectionView.frustum = view.getFrustum();
        selectionView.viewportHeight = static_cast<double>(view.getViewport().w);
        selectionView.projectionScaleY = std::abs(static_cast<double>(projection[1][1]));
        selectionView.perspective = projection[2][3] != 0.0f;

        // ---- 第 4 步: 选瓦片 ----
        // 结果在 state.selection: tiles 是要画的瓦片, awaitedTiles 是自己没数据、被后代顶替的瓦片(仍要为它们提需求)。
        // 第 6 个参数 occupied 是同一帧里前面的视图已经占用的影像瓦片, 它们和本视图的成本合并后不能超过 slotBudget;
        // 选完把本视图的成本瓦片登记进去, 供后面的视图扣除。
        state.selector.select(
            selectionView, settings, mWorldMatrix, cache ? &availabilityQuery : nullptr,
            cache ? &mGlobeManager.getImageryOccupied() : nullptr, state.selection);
        if (cache)
            mGlobeManager.addImageryOccupied(state.selection.occupiedTiles);
        state.fingerprint = fingerprint;
        state.fingerprintValid = true;
        if (state.selection.tiles.empty())
        {
            state.imagery = {};
            state.elevation.clear();
            return {};
        }

        GlobeTileCache* elevationCache = mGlobeManager.getElevationCache();
        // 需求的优先级(viewKey)需要相机的位置和朝向, 且都要换算到地球的局部空间(选择器已经换算过位置)。
        const double3& cameraPosition = state.selection.cameraPosition;
        const float3 cameraDirection = glm::normalize(glm::transpose(float3x3(mWorldMatrix)) * view.getCameraForward());

        // ---- 第 5 步: 解析影像和高程 ----
        // 影像和高程走同一段逻辑。对每块选中的瓦片, bind 做三件事: 找到可用的槽位(自己的数据没到就用最近的已驻留祖先)、
        // 标记这个槽位本帧被画着(不能被淘汰)并保留它的父瓦片(放大缩小时是现成的后备)、把这块瓦片登记为请求;
        // 如果它已经有自己的数据, 请求规划时会发现不需要再请求。
        // 数据集的最大级别通常低于地球瓦片的最大级别(比如高程只有 14 级, 瓦片选到了 17 级), 缓存会把请求和保留夹到自己的最大级别。
        // awaitedTiles 是自己没画、被后代顶替的瓦片, 它们的数据也要请求(want), 数据到了就能换成更粗更省的一块。
        // 只有第 0 张影像(底图)参与选择和槽位预算, 叠加影像跟着底图选出的瓦片走: 没有数据就退到祖先, 再没有就不画。
        auto bindLayer = [&](GlobeTileCache* layerCache, std::vector<GlobeTileBinding>& bindings, bool wantAwaited)
        {
            bindings.clear();
            if (!layerCache)
                return;

            if (wantAwaited)
            {
                for (const GlobeTileCoord& key : state.selection.awaitedTiles)
                    layerCache->want(key, cameraPosition, cameraDirection);
            }

            bindings.reserve(state.selection.tiles.size());
            for (const GlobeTileCoord& key : state.selection.tiles)
                bindings.push_back(layerCache->bind(key, cameraPosition, cameraDirection));
        };
        for (uint32_t index = 0; index < kMaxGlobeImageryLayers; ++index)
            bindLayer(mGlobeManager.getImageryCache(index), state.imagery[index], index == 0);
        bindLayer(elevationCache, state.elevation, false);

        // ---- 第 6 步: 写瓦片记录 ----
        // setViewTiles 为每块瓦片生成一条 GlobeTileRecord(位置、影像和高程的槽位及变换、四个邻居),
        // 先存在 GlobeManager 里, 等 prepare 时统一上传到 GPU。
        mGlobeManager.setViewTiles(slot, state.selection.tiles, state.imagery, mImageryOpacity, state.elevation, mWorldMatrix, getInstanceIndex(), mElevationExaggeration);
        state.recordsSerial = mGlobeManager.getViewRecordsSerial(slot);

        // ---- 第 7 步: 只返回一个 DrawItem ----
        // 整个地球就是一次 draw call: subInstanceCount 是选中的瓦片数, 每个子实例画一块瓦片(63×63 网格 + 裙边),
        // 着色器用 instanceIndex(这里是视图槽位)和子实例下标定位瓦片记录。几何体里只有索引, 顶点是着色器按下标算出来的。
        state.drawItem = DrawItem{};
        state.drawItem.material = mMaterial;
        state.drawItem.geometry = mGeometry;
        state.drawItem.instanceIndex = slot;
        state.drawItem.vertexLayout = GlobeManager::getVertexLayout();
        state.drawItem.subInstanceCount = static_cast<uint32_t>(state.selection.tiles.size());
        state.drawItem.source = this;
        return { &state.drawItem, 1 };
    }
}
