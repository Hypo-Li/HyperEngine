#pragma once
#include <array>
#include <RHI/Texture.h>
#include <RHI/CommandList.h>
#include <RenderBase/RenderBaseDefines.h>

namespace hyp
{
    class RenderBackend;
    class LumenHistory
    {
    public:
        explicit LumenHistory(RenderBackend& renderBackend) noexcept : mRenderBackend(renderBackend) {}
        ~LumenHistory() noexcept;
        LumenHistory(const LumenHistory&) = delete;
        LumenHistory& operator=(const LumenHistory&) = delete;
        void setFrameIndex(uint32_t frameIndex) noexcept { mFrameIndex = frameIndex; }
        void notifyCameraCut() noexcept;

        // 屏幕探针漫反射间接光时域重投影(M6)用: RGB 存上一帧混合后的 DiffuseIndirect, A 存
        // NumFramesAccumulated；使用 ping-pong 历史，由 compute pass 写入。
        void ensureDiffuseIndirectHistory(uint2 extent);

        void prepareDiffuseIndirectHistory(rhi::CommandList& cmdList);

        void resetDiffuseIndirectHistory() noexcept
        {
            mDiffuseIndirectHistoryValid = false;
        }

        bool isDiffuseIndirectHistoryValid() const noexcept
        {
            return mDiffuseIndirectHistoryValid && mDiffuseIndirectHistoryFrameIndex + 1u == mFrameIndex;
        }

        rhi::TextureView& getDiffuseIndirectHistoryReadView() const noexcept
        {
            return *mDiffuseIndirectHistory[mDiffuseIndirectHistoryWriteIndex ^ 1].view;
        }

        rhi::TextureView& getDiffuseIndirectHistoryWriteView() const noexcept
        {
            return *mDiffuseIndirectHistory[mDiffuseIndirectHistoryWriteIndex].view;
        }

        void swapDiffuseIndirectHistory() noexcept
        {
            mDiffuseIndirectHistoryWriteIndex ^= 1;
            mDiffuseIndirectHistoryValid = true;
            mDiffuseIndirectHistoryFrameIndex = mFrameIndex;
        }

        // 有效性沿用 isDiffuseIndirectHistoryValid()
        void ensureShortRangeAOHistory(uint2 extent);

        void prepareShortRangeAOHistory(rhi::CommandList& cmdList);

        rhi::TextureView& getShortRangeAOHistoryReadView() const noexcept
        {
            return *mShortRangeAOHistory[mShortRangeAOHistoryWriteIndex ^ 1].view;
        }

        rhi::TextureView& getShortRangeAOHistoryWriteView() const noexcept
        {
            return *mShortRangeAOHistory[mShortRangeAOHistoryWriteIndex].view;
        }

        void swapShortRangeAOHistory() noexcept
        {
            mShortRangeAOHistoryWriteIndex ^= 1;
        }

        // 屏幕探针粗糙镜面(R6 RoughSpecularIndirect)时域滤波用: RGB 存历史值, A 不用——
        // NumFramesAccumulated 沿用 mDiffuseIndirectHistory 那份, 不用再存一份。有效性同样
        // 沿用 isDiffuseIndirectHistoryValid(), 见 Document/Lumen_ScreenProbeGather_Plan.md §6.8c
        void ensureRoughSpecularIndirectHistory(uint2 extent);

        void prepareRoughSpecularIndirectHistory(rhi::CommandList& cmdList);

        rhi::TextureView& getRoughSpecularIndirectHistoryReadView() const noexcept
        {
            return *mRoughSpecularIndirectHistory[mRoughSpecularIndirectHistoryWriteIndex ^ 1].view;
        }

        rhi::TextureView& getRoughSpecularIndirectHistoryWriteView() const noexcept
        {
            return *mRoughSpecularIndirectHistory[mRoughSpecularIndirectHistoryWriteIndex].view;
        }

        void swapRoughSpecularIndirectHistory() noexcept
        {
            mRoughSpecularIndirectHistoryWriteIndex ^= 1;
        }

        // 结构化重要性采样(M7.2, Lighting PDF)用: 探针辐射度(滤波后)+ 探针线性深度两张历史,
        // 单缓冲, 跟 mSceneDepthHistory 同一个模式——读者(ScreenProbeImportanceSamplingPass 的
        // Lighting PDF pass)排在 Placement 之后、Filtering 之前, 写者(拷贝这一帧结果的 copy
        // pass)排在 Filtering 产出 ScreenProbeRadianceFiltered 之后, 读写顺序天然由这两个 pass
        // 各自的职责决定, 不需要 ping-pong。两张纹理总是一起 ensure/写入, 共用一份有效性状态。
        void ensureScreenProbeLightingHistory(uint2 radianceExtent, uint2 depthExtent);

        void prepareScreenProbeLightingHistory(rhi::CommandList& cmdList);

        void resetScreenProbeLightingHistory() noexcept
        {
            mScreenProbeLightingHistoryValid = false;
        }

        bool isScreenProbeLightingHistoryValid() const noexcept
        {
            return mScreenProbeLightingHistoryValid && mScreenProbeLightingHistoryFrameIndex + 1u == mFrameIndex;
        }

        rhi::TextureView& getScreenProbeLightingHistoryRadianceView() const noexcept
        {
            return *mScreenProbeLightingHistoryRadiance.view;
        }

        rhi::TextureView& getScreenProbeLightingHistorySceneDepthView() const noexcept
        {
            return *mScreenProbeLightingHistorySceneDepth.view;
        }

        void markScreenProbeLightingHistoryWritten() noexcept
        {
            mScreenProbeLightingHistoryValid = true;
            mScreenProbeLightingHistoryFrameIndex = mFrameIndex;
        }

        // Lumen 镜面反射时域滤波(R4)用: 一张 RGBA16F(rgb=镜面, a=亮度二阶矩)+ 一张 R8_UNORM
        // (累积帧数), ping-pong, 两张纹理共用同一份写索引/有效性状态——跟 mDiffuseIndirectHistory
        // 同一个模式。见 Document/Lumen_Reflections_Plan.md §3.4
        void ensureReflectionHistory(uint2 extent);

        void prepareReflectionHistory(rhi::CommandList& cmdList);

        void resetReflectionHistory() noexcept
        {
            mReflectionHistoryValid = false;
        }

        bool isReflectionHistoryValid() const noexcept
        {
            return mReflectionHistoryValid && mReflectionHistoryFrameIndex + 1u == mFrameIndex;
        }

        rhi::TextureView& getReflectionSpecularHistoryReadView() const noexcept
        {
            return *mReflectionSpecularHistory[mReflectionHistoryWriteIndex ^ 1].view;
        }

        rhi::TextureView& getReflectionSpecularHistoryWriteView() const noexcept
        {
            return *mReflectionSpecularHistory[mReflectionHistoryWriteIndex].view;
        }

        rhi::TextureView& getReflectionNumFramesHistoryReadView() const noexcept
        {
            return *mReflectionNumFramesHistory[mReflectionHistoryWriteIndex ^ 1].view;
        }

        rhi::TextureView& getReflectionNumFramesHistoryWriteView() const noexcept
        {
            return *mReflectionNumFramesHistory[mReflectionHistoryWriteIndex].view;
        }

        void swapReflectionHistory() noexcept
        {
            mReflectionHistoryWriteIndex ^= 1;
            mReflectionHistoryValid = true;
            mReflectionHistoryFrameIndex = mFrameIndex;
        }

    private:
        struct HistoryTexture
        {
            TRefCountPtr<rhi::Texture> texture;
            TRefCountPtr<rhi::TextureView> view;
        };
        RenderBackend& mRenderBackend;
        uint32_t mFrameIndex = ~0u;
        HistoryTexture mDiffuseIndirectHistory[2];
        uint2 mDiffuseIndirectHistoryExtent = { 0, 0 };
        uint32_t mDiffuseIndirectHistoryWriteIndex = 0;
        uint32_t mDiffuseIndirectHistoryFrameIndex = 0;
        bool mDiffuseIndirectHistoryValid = false;
        bool mDiffuseIndirectHistoryInitialized = false;

        HistoryTexture mShortRangeAOHistory[2];
        uint2 mShortRangeAOHistoryExtent = { 0, 0 };
        uint32_t mShortRangeAOHistoryWriteIndex = 0;
        bool mShortRangeAOHistoryInitialized = false;

        HistoryTexture mRoughSpecularIndirectHistory[2];
        uint2 mRoughSpecularIndirectHistoryExtent = { 0, 0 };
        uint32_t mRoughSpecularIndirectHistoryWriteIndex = 0;
        bool mRoughSpecularIndirectHistoryInitialized = false;

        HistoryTexture mScreenProbeLightingHistoryRadiance;
        HistoryTexture mScreenProbeLightingHistorySceneDepth;
        uint2 mScreenProbeLightingHistoryRadianceExtent = { 0, 0 };
        uint2 mScreenProbeLightingHistoryDepthExtent = { 0, 0 };
        uint32_t mScreenProbeLightingHistoryFrameIndex = 0;
        bool mScreenProbeLightingHistoryValid = false;
        bool mScreenProbeLightingHistoryInitialized = false;

        HistoryTexture mReflectionSpecularHistory[2];
        HistoryTexture mReflectionNumFramesHistory[2];
        uint2 mReflectionHistoryExtent = { 0, 0 };
        uint32_t mReflectionHistoryWriteIndex = 0;
        uint32_t mReflectionHistoryFrameIndex = 0;
        bool mReflectionHistoryValid = false;
        bool mReflectionHistoryInitialized = false;
    };
}
