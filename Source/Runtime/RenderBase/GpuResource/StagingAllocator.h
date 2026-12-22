#pragma once
#include <Core/Common/Api.h>
#include <optional>
#include <vector>

#include <RHI/Buffer.h>
#include <RHI/Device.h>

namespace hyp
{
    struct StagingAllocation
    {
        const rhi::Buffer* buffer;
        uint64_t offset;
        uint64_t size;
        void* mappedData;
    };

    struct StagingAllocatorStats
    {
        uint32_t pageSize = 0;
        uint32_t pageCount = 0;
        uint32_t maxPageCount = 0;
        uint32_t pendingPageCount = 0;
        uint32_t submittedPageCount = 0;
        uint32_t transientCount = 0;
        uint64_t transientBytes = 0;
    };

    class HYP_API StagingAllocator
    {
    public:
        using Allocation = StagingAllocation;

        StagingAllocator(const rhi::Device& device, uint32_t pageSize, uint32_t maxPageCount, uint32_t uploadBudgetPerFrame);

        ~StagingAllocator();

        // 预算或页用尽时返回空; 本帧第一次分配不受预算限制, 保证超预算的请求总有机会完成;
        // 只有大于一页的请求才会落到临时缓冲
        std::optional<Allocation> tryAllocate(size_t size, uint32_t alignment = 16);

        // 切块上传的块不超过它就能放进页里
        uint32_t getMaxChunkSize() const noexcept
        {
            return mPageSize / 2;
        }

        Allocation forceAllocate(size_t size, uint32_t alignment = 16);

        void commitAllocations(uint64_t signalValue);

        void reclaimAllocations(uint64_t currentValue);

        StagingAllocatorStats getStats() const;

    private:
        std::optional<Allocation> tryAllocateFromPages(size_t size, uint32_t alignment);

        Allocation allocateTransient(size_t size);

    private:
        const rhi::Device& mDevice;
        uint32_t mPageSize;
        uint32_t mMaxPageCount;
        uint32_t mUploadBudgetPerFrame;
        uint64_t mBudgetedBytesThisFrame = 0;

        struct Page
        {
            TRefCountPtr<rhi::Buffer> buffer;
            uint32_t offset = 0;
            bool isPending = false;
            void* mappedData = nullptr;
        };
        std::vector<Page> mPages;

        struct PageRecord
        {
            uint32_t pageIndex = 0;
            uint64_t signalValue = ~0ull;
        };
        std::vector<PageRecord> mPendingPages;
        std::vector<PageRecord> mSubmittedPages;

        struct TransientRecord
        {
            TRefCountPtr<rhi::Buffer> buffer;
            uint64_t signalValue = ~0ull;
        };
        std::vector<TransientRecord> mPendingTransients;
        std::vector<TransientRecord> mSubmittedTransients;
    };
}
