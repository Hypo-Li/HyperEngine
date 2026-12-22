#pragma once
#include <array>
#include <RHI/Texture.h>
#include <RHI/CommandList.h>
#include <RenderBase/RenderBaseDefines.h>

namespace hyp
{
    class RenderBackend;
    class CloudHistory
    {
    public:
        explicit CloudHistory(RenderBackend& renderBackend) noexcept : mRenderBackend(renderBackend) {}
        ~CloudHistory() noexcept;
        CloudHistory(const CloudHistory&) = delete;
        CloudHistory& operator=(const CloudHistory&) = delete;
        void setFrameIndex(uint32_t frameIndex) noexcept { mFrameIndex = frameIndex; }
        void notifyCameraCut() noexcept;

        void ensureCloudColorHistory(uint2 extent);
        void setCloudHistorySource(const void* cloud, const void* material) noexcept
        {
            if (mCloudHistorySource != cloud || mCloudHistoryMaterial != material)
            {
                resetCloudColorHistory();
                resetCloudDepthHistory();
                mCloudHistorySource = cloud;
                mCloudHistoryMaterial = material;
            }
        }
        void prepareCloudColorHistory(rhi::CommandList& cmdList);
        void resetCloudColorHistory() noexcept { mCloudColorHistoryValid = false; }
        bool isCloudColorHistoryValid() const noexcept { return mCloudColorHistoryValid && mCloudColorHistoryFrameIndex + 1u == mFrameIndex; }
        rhi::TextureView& getCloudColorHistoryReadView() const noexcept { return *mCloudColorHistory[mCloudColorHistoryWriteIndex ^ 1].view; }
        rhi::TextureView& getCloudColorHistoryWriteView() const noexcept { return *mCloudColorHistory[mCloudColorHistoryWriteIndex].view; }
        rhi::TextureView& getCloudColorNearHistoryReadView() const noexcept { return *mCloudColorNearHistory[mCloudColorHistoryWriteIndex ^ 1].view; }
        rhi::TextureView& getCloudColorNearHistoryWriteView() const noexcept { return *mCloudColorNearHistory[mCloudColorHistoryWriteIndex].view; }
        void swapCloudColorHistory() noexcept { mCloudColorHistoryWriteIndex ^= 1; mCloudColorHistoryValid = true; mCloudColorHistoryFrameIndex = mFrameIndex; }

        void ensureCloudDepthHistory(uint2 extent);
        void prepareCloudDepthHistory(rhi::CommandList& cmdList);
        void resetCloudDepthHistory() noexcept { mCloudDepthHistoryValid = false; }
        bool isCloudDepthHistoryValid() const noexcept { return mCloudDepthHistoryValid && mCloudDepthHistoryFrameIndex + 1u == mFrameIndex; }
        rhi::TextureView& getCloudDepthHistoryReadView() const noexcept { return *mCloudDepthHistory[mCloudDepthHistoryWriteIndex ^ 1].view; }
        rhi::TextureView& getCloudDepthHistoryWriteView() const noexcept { return *mCloudDepthHistory[mCloudDepthHistoryWriteIndex].view; }
        void swapCloudDepthHistory() noexcept { mCloudDepthHistoryWriteIndex ^= 1; mCloudDepthHistoryValid = true; mCloudDepthHistoryFrameIndex = mFrameIndex; }

    private:
        struct HistoryTexture
        {
            TRefCountPtr<rhi::Texture> texture;
            TRefCountPtr<rhi::TextureView> view;
        };
        RenderBackend& mRenderBackend;
        uint32_t mFrameIndex = ~0u;
        HistoryTexture mCloudColorHistory[2];
        HistoryTexture mCloudColorNearHistory[2];
        const void* mCloudHistorySource = nullptr;
        const void* mCloudHistoryMaterial = nullptr;
        uint2 mCloudColorHistoryExtent = { 0, 0 };
        uint32_t mCloudColorHistoryWriteIndex = 0;
        bool mCloudColorHistoryValid = false;
        uint32_t mCloudColorHistoryFrameIndex = 0;
        bool mCloudColorHistoryInitialized = false;

        HistoryTexture mCloudDepthHistory[2];
        uint2 mCloudDepthHistoryExtent = { 0, 0 };
        uint32_t mCloudDepthHistoryWriteIndex = 0;
        bool mCloudDepthHistoryValid = false;
        uint32_t mCloudDepthHistoryFrameIndex = 0;
        bool mCloudDepthHistoryInitialized = false;

    };
}
