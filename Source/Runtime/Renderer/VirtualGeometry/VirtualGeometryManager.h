#pragma once
#include <RenderBase/GpuResource/RangeTable.h>
#include <Renderer/VirtualGeometry/VirtualGeometryFormat.h>

#include <Core/Common/WorkerThreadPool.h>
#include <Core/Math/Vector.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hyp
{
    class RenderBackend;

    struct VirtualGeometryMeshData
    {
        float3 boundsOrigin;
        uint32_t hierarchyOffset;
        float3 boundsExtent;
        uint32_t rootNodeIndex;
        float boundsRadius;
        uint32_t meshIdAndGen;
        uint32_t padding1;
        uint32_t padding2;
    };
    static_assert(sizeof(VirtualGeometryMeshData) == 48, "VirtualGeometryMeshData 必须和 shader 里的 std430 布局一致");

    struct VirtualGeometryStreamingRequest
    {
        uint32_t meshIdAndGen;
        uint32_t pageRangeKey;
        uint32_t priority;
    };
    static_assert(sizeof(VirtualGeometryStreamingRequest) == 12, "VirtualGeometryStreamingRequest 必须和 shader 布局一致");

    constexpr uint32_t kMaxVGStreamingRequests = 1u << 12;
    constexpr uint64_t kVGStreamingRequestBufferSize = sizeof(uint32_t) + static_cast<uint64_t>(kMaxVGStreamingRequests) * sizeof(VirtualGeometryStreamingRequest);

    constexpr uint32_t kVGInstanceFlagReceiveDecals = 1u;
    constexpr uint32_t kVGInstanceFlagCastShadow = 1u << 1;

    struct VirtualGeometryInstanceData
    {
        uint32_t instanceIndex;
        uint32_t meshIndex;
        uint32_t flags;
        uint32_t doubleSidedMaterialMaskLo;
        uint32_t doubleSidedMaterialMaskHi;
        uint32_t maskedMaterialMaskLo;
        uint32_t maskedMaterialMaskHi;
        uint32_t padding;
    };
    static_assert(sizeof(VirtualGeometryInstanceData) == 32, "VirtualGeometryInstanceData 必须和 shader 里的 std430 布局一致");

    class VirtualGeometryManager
    {
    public:
        static constexpr uint32_t kInvalidInstanceId = UINT32_MAX;

        explicit VirtualGeometryManager(RenderBackend& renderBackend);

        ~VirtualGeometryManager();

        VirtualGeometryManager(const VirtualGeometryManager&) = delete;
        VirtualGeometryManager& operator=(const VirtualGeometryManager&) = delete;

        uint32_t addInstance(uint32_t instanceIndex, std::shared_ptr<const vg::MeshSource> source, bool receiveDecals = true, bool castShadow = true, uint64_t doubleSidedMaterialMask = 0ull, uint64_t maskedMaterialMask = 0ull);

        void setInstanceReceiveDecals(uint32_t instanceId, bool receiveDecals);

        void setInstanceCastShadow(uint32_t instanceId, bool castShadow);

        void setInstanceDoubleSidedMask(uint32_t instanceId, uint64_t doubleSidedMaterialMask);

        void setInstanceMaskedMask(uint32_t instanceId, uint64_t maskedMaterialMask);

        const VirtualGeometryInstanceData* getInstanceData(uint32_t instanceId) const noexcept;

        void removeInstance(uint32_t instanceId);

        uint32_t getInstanceCount() const noexcept
        {
            return mInstanceCount;
        }

        void prepare(rhi::CommandList& cmdList);

        bool hasPendingUploads() const noexcept;

        uint32_t getInstanceSlotCount() const noexcept
        {
            return mInstanceSlotCount;
        }

        uint32_t getMaxHierarchyDepth() const noexcept;

        // 增量安装/卸载单个 Streaming Page（供流式调度器调用）
        bool installStreamingPage(uint32_t meshId, uint32_t pageIndex, std::span<const uint8_t> pageBulkBytes);

        bool uninstallStreamingPage(uint32_t meshId, uint32_t pageIndex, bool applyFixup = true);

        bool canUninstallStreamingPage(uint32_t meshId, uint32_t pageIndex) const noexcept;

        uint32_t getMeshCount() const noexcept
        {
            return static_cast<uint32_t>(mMeshes.size());
        }

        const vg::MeshSource* getMeshSource(uint32_t meshId) const noexcept;

        bool isPageResident(uint32_t meshId, uint32_t pageIndex) const noexcept;

        rhi::Buffer& getPagePoolBuffer() const noexcept
        {
            return *mPagePool.getBuffer();
        }

        rhi::Buffer& getPageTableBuffer() const noexcept
        {
            return *mPageTable.getBuffer();
        }

        rhi::Buffer& getHierarchyNodeBuffer() const noexcept
        {
            return *mHierarchyNodes.getBuffer();
        }

        rhi::Buffer& getMeshTableBuffer() const noexcept
        {
            return *mMeshTable.getBuffer();
        }

        rhi::Buffer& getInstanceTableBuffer() const noexcept
        {
            return *mInstanceTable.getBuffer();
        }

        rhi::Buffer* getStreamingRequestBuffer() const noexcept
        {
            return mStreamingRequestBuffer.get();
        }

        bool consumeStreamingRequestBufferFirstInit() noexcept
        {
            const bool first = !mStreamingRequestBufferInitialized;
            mStreamingRequestBufferInitialized = true;
            return first;
        }

        TRefCountPtr<rhi::Buffer> acquireStreamingReadbackBuffer() noexcept;

        void enqueueCompletedStreamingRequests(std::span<const VirtualGeometryStreamingRequest> requests);

        const std::shared_ptr<bool>& getAliveGuard() const noexcept
        {
            return mAliveGuard;
        }

        float getDynamicPixelErrorScale() const noexcept
        {
            return mDynamicPixelErrorScale;
        }

    private:
        static constexpr uint32_t kInvalidPageOffset = std::numeric_limits<uint32_t>::max();

        struct ParsedFixupChunk
        {
            std::vector<vg::GroupFixup> groups;
            std::vector<vg::PartFixup> parts;
            std::vector<vg::ParentFixup> parents;
            std::vector<uint32_t> locations;
            std::vector<uint16_t> reconsiderPages;
            std::vector<uint8_t> meshletIndices;
        };

        struct PageSlot
        {
            uint32_t offset = kInvalidPageOffset;
            uint32_t dwordCount = 0;
            uint32_t meshletCount = 0;
            uint32_t residentDependentCount = 0;
            uint32_t residentListIndex = UINT32_MAX;
            uint64_t lastRequestedFrame = 0;
            bool isRoot = false;
            bool isResident = false;
            bool isIORequested = false;
            std::unique_ptr<ParsedFixupChunk> fixupChunk;
            std::vector<uint32_t> meshletFlags;
        };

        struct ReadyStreamingPage
        {
            uint32_t meshId = 0;
            uint32_t generation = 0;
            uint32_t pageIndex = 0;
            uint32_t priority = 0;
            uint32_t bulkSize = 0;
            uint32_t meshletCount = 0;
            bool success = false;
            std::unique_ptr<ParsedFixupChunk> fixupChunk;
            std::vector<uint32_t> pageWords;
            std::vector<uint32_t> meshletFlags;
        };

        struct MeshEntry
        {
            std::shared_ptr<const vg::MeshSource> source;
            uint32_t refCount = 0;
            uint32_t generation = 1;
            uint32_t nodeBase = 0;
            uint32_t nodeCount = 0;
            uint32_t pageTableBase = 0;
            uint32_t pageTableCount = 0;
            uint32_t hierarchyDepth = 0;
            std::vector<vg::HierarchyNode> nodes;
            std::vector<PageSlot> pages;
        };

        struct FrameFixupDirtyState
        {
            std::vector<uint32_t> dirtyNodes;
            std::vector<std::pair<uint32_t, uint32_t>> dirtyMeshletFlags;
            std::vector<uint32_t> dirtyPageTablePages;
            std::unordered_map<uint32_t, std::vector<uint32_t>> pendingNewPages;
        };

        struct InstanceEntry
        {
            VirtualGeometryInstanceData data{ UINT32_MAX, kInvalidInstanceId, 0, 0, 0, 0 };
        };

        uint32_t findMesh(const uint128_t& key) const noexcept;

        bool loadMesh(MeshEntry& mesh);

        void releaseMesh(MeshEntry& mesh) noexcept;

        static bool parseFixupChunk(std::span<const uint8_t> bytes, ParsedFixupChunk& out);

        bool arePageDependenciesResident(const MeshEntry& mesh, vg::PageRangeKey pageRangeKey, uint32_t pageToExclude = UINT32_MAX) const noexcept;

        bool applyPageFixups(
            MeshEntry& mesh,
            uint32_t pageIndex,
            uint32_t pageToExclude,
            bool uninstall,
            bool allowReconsider,
            bool allowReinstall,
            std::vector<uint32_t>& dirtyNodes,
            std::vector<std::pair<uint32_t, uint32_t>>& dirtyMeshletFlags);

        void flushFrameFixupUploads();

        void deferFreePagePoolRange(uint32_t offset, uint32_t dwordCount);

        bool installParsedStreamingPage(ReadyStreamingPage& readyPage);

        void installReadyStreamingPages();

        void processCompletedStreamingRequests();

        bool evictStreamingPagesForBudget(uint32_t requiredFreeDwords, const std::unordered_set<uint64_t>& protectedDependencies);

        void writeInstanceSlot(uint32_t slot, const VirtualGeometryInstanceData& data);

    private:
        RenderBackend& mRenderBackend;
        std::shared_ptr<bool> mAliveGuard;
        TRangeTable<uint32_t> mPagePool;
        TRangeTable<uint32_t> mPageTable;
        TRangeTable<vg::HierarchyNode> mHierarchyNodes;
        TRangeTable<VirtualGeometryMeshData> mMeshTable;
        TRangeTable<VirtualGeometryInstanceData> mInstanceTable;

        TRefCountPtr<rhi::Buffer> mStreamingRequestBuffer;
        bool mStreamingRequestBufferInitialized = false;
        std::array<TRefCountPtr<rhi::Buffer>, 4> mStreamingReadbackBuffers;
        uint32_t mStreamingReadbackIndex = 0;

        std::mutex mReadbackMutex;
        std::vector<VirtualGeometryStreamingRequest> mCompletedRequests;
        std::mutex mReadyMutex;
        std::vector<ReadyStreamingPage> mReadyPages;
        std::vector<ReadyStreamingPage> mDeferredReadyPages;
        std::atomic<uint32_t> mInFlightIOCount{ 0 };
        std::vector<std::pair<uint32_t, uint32_t>> mResidentStreamingPages;
        std::unordered_map<uint32_t, FrameFixupDirtyState> mFrameDirtyFixups;
        uint64_t mCurrentFrame = 0;
        uint32_t mAllocatedStreamingDwords = 0;
        float mDynamicPixelErrorScale = 1.0f;
        bool mPoolPressureBlockedInstall = false;

        std::vector<MeshEntry> mMeshes;
        std::vector<uint32_t> mFreeMeshIds;

        std::vector<InstanceEntry> mInstances;
        std::vector<uint32_t> mFreeInstanceIds;
        uint32_t mInstanceCount = 0;
        uint32_t mInstanceSlotCount = 0;

        WorkerThreadPool mStreamingIOPool;
    };
}
