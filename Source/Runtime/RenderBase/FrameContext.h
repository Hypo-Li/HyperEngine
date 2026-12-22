#pragma once
#include <Core/Common/Api.h>
#include <RenderBase/Profiling/FrameTiming.h>
#include <RenderBase/Profiling/GpuTimer.h>
#include <RenderBase/RenderBaseDefines.h>
#include <RenderBase/Proxy/ProxyManager.h>
#include <RenderBase/RenderGraph/RenderGraph.h>
#include <RenderBase/Shader/Shader.h>

#include <Core/Common/Timer.h>
#include <RHI/Fence.h>
#include <RHI/CommandList.h>

#include <deque>
#include <memory>

namespace hyp
{
    class RenderBackend;
    class DeferredTaskQueue;
    class HYP_API FrameContext
    {
    public:
        FrameContext(RenderBackend& renderBackend);

        void beginFrame(bool timingCapture = false);

        void endFrame() noexcept;

        void render(float deltaTime);

        bool isTimingCapture() const noexcept
        {
            return mTimingCapture;
        }

        Timer& getCommandTimer() noexcept
        {
            return mTimers.command;
        }

        Timer& getCullTimer() noexcept
        {
            return mTimers.cull;
        }

        Timer& getGraphBuildTimer() noexcept { return mTimers.graphBuild; }
        void recordPassTiming(HString name, float ms) { mPassTimings.push_back({ name, ms }); }

        void recordIdleSpan(const Timer& timer);

        RenderTimingSnapshot takeTimingSnapshot();

        uint2 getSwapchainExtent() const noexcept;

        // TAA jitter 用: 相机在构建 SceneView/ViewData 时(Scene.cpp 的 enqueueLambda 回调,
        // 发生在任何 RenderGraph pass 执行之前)需要一个权威的帧号来算抖动序列的下标——不能用
        // mutable 自增状态, 那样多调用一次就会让序列跑飞, 见 CameraProxy::getSceneViewGroup()
        // 的用法
        uint32_t getFrameIndex() const noexcept
        {
            return mFrameIndex;
        }

        ProxyManager& getProxyManager() noexcept;

        MaterialShaderManager& getMaterialShaderManager() noexcept;

        DeferredTaskQueue& getDeferredTaskQueue() noexcept;

        rg::RenderGraph& getRenderGraph() noexcept
        {
            return *mRenderGraph;
        }

    private:
        struct FrameTimers
        {
            Timer frame;
            Timer command;
            Timer cull;
            Timer graphBuild;
            Timer graphCompile;
            Timer record;
            Timer submit;
            Timer render;
            Timer waitFence;
            Timer waitAcquire;
            Timer waitPresent;
        };

        bool tryResizeSwapchain(uint2 extent);

        void recordRenderThreadTiming(uint32_t frameIndex);

        void collectGpuTiming();

    private:
        RenderBackend& mRenderBackend;
        rhi::Swapchain* mSwapchain;
        uint2 mLastFramebufferSize = { 0, 0 };

        uint32_t mFrameIndex = 0;
        uint32_t mFlightIndex = 0;
        double mTime = 0.0;
        // TAA motion vector 用: 上一帧上传给 uFrameData 的 wrappedTime/timeWrapCount, 见
        // render() 里的更新逻辑和 FrameData::prevWrappedTime 的注释
        float mPrevWrappedTime = 0.0f;
        uint32_t mPrevTimeWrapCount = 0;
        TRefCountPtr<rhi::CommandList> mCommandLists[kMaxFramesInFlight];
        TRefCountPtr<rhi::Fence> mFrameFence;
        uint64_t mCurrentFenceValue = 0;
        uint64_t mLastFenceValues[kMaxFramesInFlight] = {};

        rg::TransientResources mTransientResources;
        std::unique_ptr<rg::RenderGraph> mRenderGraph;

        std::unique_ptr<GpuTimer> mGpuTimer;
        bool mTimingCapture = false;
        bool mAcquiringSwapchain = false;
        FrameTimers mTimers;
        std::vector<TimeSpan> mIdleSpans;
        std::vector<TimeSpan> mResizeWaitSpans;
        std::vector<CpuPassTiming> mPassTimings;
        std::deque<RenderThreadFrameTiming> mRenderThreadFrames;
        std::deque<GpuFrameTiming> mGpuFrames;
    };
}
