#pragma once
#include <Renderer/Proxy/Drawable/MeshRenderProxy.h>
#include <Renderer/Lumen/SurfaceCachePageAllocator.h>
#include <Renderer/VirtualGeometry/VirtualGeometryManager.h>

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace hyp
{
    class MeshShapeProxy;
    class StaticMeshRenderProxy;

    // 一张卡想从当前已分配的分辨率切换到 resolution
    struct SurfaceCacheCardRequest
    {
        StaticMeshRenderProxy* proxy;
        uint32_t cardIndex;
        int32_t resolution;
        float viewerDistance;
    };

    enum class SurfaceCacheCardRequestResult
    {
        Applied,
        Deferred, // 临时捕获图集放不下, 这张卡保持旧分配
        Failed    // 物理图集或页表放不下, 这张卡现在没有页
    };

    // 一张卡重分配后其中一页需要捕获: 画进临时捕获图集的 captureRegion, 再拷到物理图集的 atlasRegion
    struct SurfaceCachePageCapture
    {
        StaticMeshRenderProxy* proxy;
        uint32_t cardIndex;
        int2 pageIndex;
        int2 pageCount;
        SurfaceCachePageRegion captureRegion;
        SurfaceCachePageRegion atlasRegion;
        bool isNewAllocation; // 新分配的页才需要重置光照, 刷新和失效的页保留原有光照
    };

    // 一张卡的光照更新状态, 由 LumenScene::updateLightingSchedule() 维护
    struct SurfaceCacheCardLightingState
    {
        float viewerDistance = 0.0f;
        uint32_t lastDirectUpdateFrame = 0;
        uint32_t lastIndirectUpdateFrame = 0;
        uint32_t indirectTemporalIndex = 0;
    };

    class StaticMeshRenderProxy : public MeshRenderProxy
    {
    public:
        StaticMeshRenderProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~StaticMeshRenderProxy() noexcept override;

        VertexLayoutType getVertexLayoutType() const noexcept override;

        void setBounds(BoxSphereBoundsd bounds) noexcept override;

        void setMobility(Mobility mobility) noexcept override;

        void setVisible(bool visible) noexcept override;

        void setReceiveDecals(bool receiveDecals) noexcept override;

        void setRenderMask(uint32_t renderMask) noexcept override;

        std::span<const DrawItem> getDrawItems(const SceneView& view) const noexcept override
        {
            return isVirtualGeometry() ? std::span<const DrawItem>() : getDrawItemsLOD0();
        }

        // source 为空表示关闭
        void setVirtualGeometry(std::shared_ptr<const vg::MeshSource> source, std::vector<MaterialProxy*> materials);

        std::span<MaterialProxy* const> getVirtualGeometryMaterials() const noexcept { return mVirtualGeometryMaterials; }

        bool getVirtualGeometryReceiveDecals() const noexcept { return mVirtualGeometryReceiveDecals; }

        bool getVirtualGeometryCastShadow() const noexcept { return mVirtualGeometryCastShadow; }

        uint64_t getVirtualGeometryDoubleSidedMask() const noexcept { return mVirtualGeometryDoubleSidedMask; }
        uint64_t getVirtualGeometryMaskedMask() const noexcept { return mVirtualGeometryMaskedMask; }

        bool isVirtualGeometry() const noexcept
        {
            return mVirtualGeometryInstanceId != VirtualGeometryManager::kInvalidInstanceId;
        }

        uint32_t getVirtualGeometryInstanceId() const noexcept
        {
            return mVirtualGeometryInstanceId;
        }

        void setVirtualGeometryInstanceId(uint32_t instanceId) noexcept
        {
            mVirtualGeometryInstanceId = instanceId;
        }

        // Mesh 资产级别的形状代理(距离场 + Mesh Card), 由 StaticMeshRenderer 在
        // updateProxyDrawItems() 里解析对应 Mesh 的句柄后填入。没有 Mesh(比如
        // Inspector 里把 Mesh 重置成 None)时保持 nullptr——所有消费方(未来画场景
        // SDF 的 Pass)都必须自己判空跳过, 不能假设它一定存在
        //
        // 换成不同的 MeshShapeProxy(包括换成 nullptr)之前必须先释放旧 card 页——旧
        // ranges 记录的是旧 mesh 的卡片数量, 对新 mesh 完全没有意义
        void setMeshShapeProxy(MeshShapeProxy* meshShapeProxy) noexcept;

        MeshShapeProxy* getMeshShapeProxy() const noexcept
        {
            return mMeshShapeProxy;
        }

        // ----------------------------- Lumen Card Capture 相关 -----------------------------

        // 按世界变换和到全部相机的最近距离算每张 card 的期望分辨率(公式见 .cpp),
        // 与当前已分配分辨率不同的产出一个请求; 必要时先分配该实例的 ranges 区间
        void collectCardRequests(
            const WorldMatrix& objectToWorld,
            std::span<const double3> cameraWorldPositions,
            std::vector<SurfaceCacheCardRequest>& requests);

        // 先在临时捕获图集里占位, 再释放这张卡的旧页并按 resolution 在物理图集里重新分配;
        // Applied 时把需要捕获的各页追加到 captures
        SurfaceCacheCardRequestResult applyCardRequest(
            uint32_t cardIndex,
            int32_t resolution,
            SurfaceCachePageAllocator& captureAllocator,
            std::vector<SurfaceCachePageCapture>& captures);

        SurfaceCachePageRegion getCardPageRegion(uint32_t cardIndex, uint32_t pageLinearIndex) const;

        // 在临时捕获图集里占位, 成功则把这一页追加到 captures(不重置光照); 临时捕获图集放不下返回 false,
        // 实例没有可画内容时视为已处理并返回 true
        bool recapturePage(
            uint32_t cardIndex,
            uint32_t pageLinearIndex,
            SurfaceCachePageAllocator& captureAllocator,
            std::vector<SurfaceCachePageCapture>& captures);

        SurfaceCacheCardLightingState& getCardLightingState(uint32_t cardIndex) noexcept
        {
            return mCardLightingStates[cardIndex];
        }

        // 把全部驻留页推入重捕获队列, 没有驻留页时是 no-op
        void invalidateCards() noexcept;

        // 采样阶段(MeshSDFScene.slang)通过 push constant 里的 cardRangeSlotBase 字段拿到
        // 这个值——只有 hasCardRanges() 为 true 时才有意义
        uint32_t getCardRangeSlotBase() const noexcept
        {
            return mCardRangeSlotBase;
        }

        // 这个实例的 ranges 区间是否存在, 区间存在不代表每张卡都有页(页数为 (0,0) 的卡由消费方跳过)。
        // false 时 mCardRangeSlotBase 是陈旧值, 消费方必须先检查这个再读它
        bool hasCardRanges() const noexcept
        {
            return mHasCardRanges;
        }

        // 释放这个实例名下的 card ranges/payload/物理页, 没有 mHasCardRanges 时是 no-op
        void freeCardPages() noexcept;

    protected:
        void onDrawItemsChanged() override;

    private:
        // 为全部 card 分配 ranges 区间并初始化为 (0,0); 共享表空间不足时返回 false
        bool allocateCardRanges(uint32_t cardCount);

        void syncGlobalDistanceFieldFlags(bool candidate) noexcept;

    private:
        MeshShapeProxy* mMeshShapeProxy = nullptr;

        std::shared_ptr<const vg::MeshSource> mVirtualGeometrySource;
        std::vector<MaterialProxy*> mVirtualGeometryMaterials;
        bool mVirtualGeometryReceiveDecals;
        bool mVirtualGeometryCastShadow;
        uint64_t mVirtualGeometryDoubleSidedMask = 0ull;
        uint64_t mVirtualGeometryMaskedMask = 0ull;
        uint32_t mVirtualGeometryInstanceId = VirtualGeometryManager::kInvalidInstanceId;

        uint32_t mCardRangeSlotBase = 0; // 这个实例的 ranges 记录在 SurfaceCacheAtlas 共享表里的起始下标, 只在 mHasCardRanges 为 true 时有意义
        bool mHasCardRanges = false;

        // 每张卡当前已分配的分辨率(texel, 不是页数), 0 表示没有页; 只在 mHasCardRanges 为 true 时有意义
        std::vector<int32_t> mCardResolutions;

        // 每张卡在 SurfaceCacheRecaptureQueue 里的记录起始 id, 只在对应 mCardResolutions 非 0 时有意义
        std::vector<uint32_t> mCardRecordBases;

        // 只在 mHasCardRanges 为 true 时有意义, 大小等于 mCardResolutions
        std::vector<SurfaceCacheCardLightingState> mCardLightingStates;
    };

    template <>
    struct TProxyTraits<ProxyType::Static_Mesh_Render>
    {
        using Proxy = StaticMeshRenderProxy;
    };
}
