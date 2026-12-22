#pragma once
#include <array>
#include <RHI/Texture.h>
#include <RHI/CommandList.h>
#include <RenderBase/RenderBaseDefines.h>

namespace hyp
{
    class RenderBackend;
    // Shared previous-frame scene color and opaque depth for one view.
    class SceneHistory
    {
    public:
        explicit SceneHistory(RenderBackend& backend) noexcept : mRenderBackend(backend) {}
        ~SceneHistory() noexcept;
        SceneHistory(const SceneHistory&) = delete;
        SceneHistory& operator=(const SceneHistory&) = delete;
        void setFrameIndex(uint32_t frameIndex) noexcept { mFrameIndex = frameIndex; }
        void notifyCameraCut() noexcept { resetSceneColorHistory(); resetSceneDepthHistory(); resetSceneHZBHistory(); }

        // 场景颜色使用两张常驻的 ping-pong history 纹理——相机常驻,
        // 每帧 import 进 render graph, 不是 render graph 自己的 transient 资源, 否则跨帧就拿不到
        // 上一帧的结果。按当前 viewport 尺寸懒创建/重建(尺寸变了就重建并作废旧内容),
        // 只应该由 TAAPass 在 builder 阶段调用一次。extent 为 0(viewport 还没确定)时什么都不做。
        void ensureSceneColorHistory(uint2 extent);

        // history 是 render graph 外部持有的常驻纹理, import 时声明的默认状态是 Shader_Sampled。
        // 新建/resize 后先在 Upload pass 中完成一次真实的 Undefined -> Shader_Sampled 转换,
        // 后续 render graph 才能把这个默认状态当作可信的跨帧状态。
        void prepareSceneColorHistory(rhi::CommandList& cmdList);

        void resetSceneColorHistory() noexcept
        {
            mSceneColorHistoryValid = false;
        }

        bool isSceneColorHistoryValid() const noexcept
        {
            return mSceneColorHistoryValid && mSceneColorHistoryFrameIndex + 1u == mFrameIndex;
        }

        rhi::TextureView& getSceneColorHistoryReadView() const noexcept
        {
            return *mSceneColorHistory[mSceneColorHistoryWriteIndex ^ 1].view;
        }

        rhi::TextureView& getSceneColorHistoryWriteView() const noexcept
        {
            return *mSceneColorHistory[mSceneColorHistoryWriteIndex].view;
        }

        // TAA 或颜色拷贝 pass 写入后翻转读写角色并标记有效。
        void swapSceneColorHistory() noexcept
        {
            mSceneColorHistoryWriteIndex ^= 1;
            mSceneColorHistoryValid = true;
            mSceneColorHistoryFrameIndex = mFrameIndex;
        }

        // 只有屏幕探针追踪运行时才写这张历史深度, 所以有效性按"上一帧刚写过"判断
        void ensureSceneDepthHistory(uint2 extent);

        void prepareSceneDepthHistory(rhi::CommandList& cmdList);

        void resetSceneDepthHistory() noexcept
        {
            mSceneDepthHistoryValid = false;
        }

        bool isSceneDepthHistoryValid() const noexcept
        {
            return mSceneDepthHistoryValid && mSceneDepthHistoryFrameIndex + 1u == mFrameIndex;
        }

        rhi::TextureView& getSceneDepthHistoryView() const noexcept
        {
            return *mSceneDepthHistory.view;
        }

        void markSceneDepthHistoryWritten() noexcept
        {
            mSceneDepthHistoryValid = true;
            mSceneDepthHistoryFrameIndex = mFrameIndex;
        }

        void ensureSceneHZBHistory(uint2 sceneExtent, uint2 baseExtent, uint32_t mipCount);
        void prepareSceneHZBHistory(rhi::CommandList& cmdList);
        void resetSceneHZBHistory() noexcept { mSceneHZBHistoryValid = false; }
        bool isSceneHZBHistoryValid() const noexcept
        {
            return mSceneHZBHistoryValid && mSceneHZBHistoryFrameIndex + 1u == mFrameIndex;
        }
        rhi::TextureView& getSceneHZBHistoryReadView() const noexcept
        {
            return *mSceneHZBHistory[mSceneHZBHistoryWriteIndex ^ 1u].view;
        }
        rhi::TextureView& getSceneHZBHistoryWriteView() const noexcept
        {
            return *mSceneHZBHistory[mSceneHZBHistoryWriteIndex].view;
        }
        void swapSceneHZBHistory() noexcept
        {
            mSceneHZBHistoryWriteIndex ^= 1u;
            mSceneHZBHistoryValid = true;
            mSceneHZBHistoryFrameIndex = mFrameIndex;
        }

    private:
        struct HistoryTexture { TRefCountPtr<rhi::Texture> texture; TRefCountPtr<rhi::TextureView> view; };
        RenderBackend& mRenderBackend;
        uint32_t mFrameIndex = ~0u;
        HistoryTexture mSceneColorHistory[2];
        uint2 mSceneColorHistoryExtent = { 0, 0 };
        uint32_t mSceneColorHistoryWriteIndex = 0;
        bool mSceneColorHistoryValid = false;
        bool mSceneColorHistoryInitialized = false;

        uint32_t mSceneColorHistoryFrameIndex = 0;
        HistoryTexture mSceneHZBHistory[2];
        uint2 mSceneHZBHistorySceneExtent = { 0, 0 };
        uint2 mSceneHZBHistoryBaseExtent = { 0, 0 };
        uint32_t mSceneHZBHistoryMipCount = 0;
        uint32_t mSceneHZBHistoryWriteIndex = 0;
        uint32_t mSceneHZBHistoryFrameIndex = 0;
        bool mSceneHZBHistoryValid = false;
        bool mSceneHZBHistoryInitialized = false;
        HistoryTexture mSceneDepthHistory;
        uint2 mSceneDepthHistoryExtent = { 0, 0 };
        uint32_t mSceneDepthHistoryFrameIndex = 0;
        bool mSceneDepthHistoryValid = false;
        bool mSceneDepthHistoryInitialized = false;

    };
}
