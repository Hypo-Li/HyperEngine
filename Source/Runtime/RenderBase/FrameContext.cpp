#include <RenderBase/FrameContext.h>
#include <RenderBase/RenderBackend.h>

#include <algorithm>
#include <iterator>
#include <optional>

namespace hyp
{
    namespace
    {
        constexpr size_t kMaxTimingFrames = 512;

        float toMs(double seconds) noexcept
        {
            return static_cast<float>(std::max(seconds, 0.0) * 1000.0);
        }
    }

    FrameContext::FrameContext(RenderBackend& renderBackend) :
        mRenderBackend(renderBackend),
        mTransientResources(mRenderBackend.getDevice())
    {
        auto& device = mRenderBackend.getDevice();
        mSwapchain = device.getSwapchain();

        for (int i = 0; i < kMaxFramesInFlight; ++i)
        {
            mCommandLists[i] = device.createCommandList(rhi::QueueType::Graphics);
        }

        mFrameFence = device.createFence();

        if (device.getFeatures().timestampQuery)
            mGpuTimer = std::make_unique<GpuTimer>(device);
    }

    void FrameContext::beginFrame(bool timingCapture)
    {
        mTimingCapture = timingCapture;
        if (mTimingCapture)
        {
            mTimers = FrameTimers{};
            mIdleSpans.clear();
            mResizeWaitSpans.clear();
            mPassTimings.clear();
            mTimers.frame.start();
            mTimers.command.start();
        }

        mRenderGraph = std::make_unique<rg::RenderGraph>(mTransientResources, *mSwapchain);
        mRenderBackend.getStagingAllocator().reclaimAllocations(mFrameFence->getCompletedValue());
    }

    void FrameContext::endFrame() noexcept
    {
        const uint32_t frameIndex = mFrameIndex;

        mRenderGraph = nullptr;
        ++mFrameIndex;
        mFlightIndex = (mFlightIndex + 1) % kMaxFramesInFlight;
        mRenderBackend.getDeferredTaskQueue().tick();

        if (mTimingCapture)
            recordRenderThreadTiming(frameIndex);
        mTimingCapture = false;
    }

    void FrameContext::recordIdleSpan(const Timer& timer)
    {
        constexpr size_t kMaxIdleSpans = 64;
        constexpr double kMergeGapSeconds = 0.0002;

        const double begin = timer.startSeconds();
        const double seconds = timer.totalSeconds();
        if (!mIdleSpans.empty())
        {
            TimeSpan& last = mIdleSpans.back();
            const double lastEnd = last.beginSeconds + last.durationMs * 1e-3;
            if (begin - lastEnd < kMergeGapSeconds || mIdleSpans.size() >= kMaxIdleSpans)
            {
                last.durationMs = static_cast<float>((begin + seconds - last.beginSeconds) * 1e3);
                return;
            }
        }
        mIdleSpans.push_back(TimeSpan{ begin, static_cast<float>(seconds * 1e3) });
    }

    void FrameContext::render(float deltaTime)
    {
        mTime += deltaTime;

        std::optional<ScopedTimer> renderTimer;
        if (mTimingCapture)
            renderTimer.emplace(mTimers.render);

        {
            std::optional<ScopedTimer> timer;
            if (mTimingCapture) timer.emplace(mTimers.graphCompile);
            mRenderGraph->compile();
        }

        auto& cmdList = *mCommandLists[mFlightIndex];
        uint64_t completedValue = mLastFenceValues[mFlightIndex];
        {
            std::optional<ScopedTimer> fenceTimer;
            if (mTimingCapture)
                fenceTimer.emplace(mTimers.waitFence);
            mFrameFence->wait(completedValue);
        }
        collectGpuTiming();

        uint2 framebufferSize = mRenderBackend.getWindow().getFramebufferSize();
        if (framebufferSize.x == 0 || framebufferSize.y == 0)
            return;

        if (framebufferSize != mLastFramebufferSize)
        {
            mLastFramebufferSize = framebufferSize;
            tryResizeSwapchain(framebufferSize);
        }
        
        uint32_t swapchainImageIndex = 0;
        {
            std::optional<ScopedTimer> acquireTimer;
            if (mTimingCapture)
                acquireTimer.emplace(mTimers.waitAcquire);
            mAcquiringSwapchain = true;
            rhi::SwapchainStatus acquireResult = mSwapchain->acquireNextTexture();
            while (acquireResult == rhi::SwapchainStatus::Outdated ||
                acquireResult == rhi::SwapchainStatus::Suboptimal)
            {
                uint2 newSize = mRenderBackend.getWindow().getFramebufferSize();
                if (tryResizeSwapchain(newSize))
                {
                    acquireResult = mSwapchain->acquireNextTexture();
                }
                else
                {
                    mAcquiringSwapchain = false;
                    return;
                }
            }
            mAcquiringSwapchain = false;
        }
        if (mTimingCapture) mTimers.record.start();
        cmdList.reset();

        const bool gpuTiming = mTimingCapture && mGpuTimer;
        if (gpuTiming)
            mGpuTimer->beginFrame(cmdList, mFlightIndex, mFrameIndex);

        // record
        // 占位 GPU 资源(白/黑纹理、DfgLut、通用占位 uniform buffer)只需要创建一次: 这里
        // cmdList 刚 reset 完、还没有任何 render/compute pass encoder 活跃, 天然满足创建过程
        // 插入 barrier 的约束, 不需要像各 Pass 自己懒加载那样单独包一个 RenderGraph TransferPass
        mRenderBackend.getDefaultResources().ensureUploaded(cmdList);

        // 共享资源不依赖场景。生成 Mip 会占用图形管线的 set 0，须在绑定全局资源前完成。
        mRenderBackend.getPrepareQueue().flush(cmdList);

        auto& globalBindings = mRenderBackend.getGlobalBindings();
        FrameData frameData;
        frameData.wrappedTime = static_cast<float>(std::fmod(mTime, 3600.0));
        frameData.timeWrapCount = static_cast<uint32_t>(mTime / 3600.0);
        frameData.deltaTime = deltaTime;
        frameData.frameIndex = mFrameIndex;
        frameData.prevWrappedTime = mPrevWrappedTime;
        frameData.prevTimeWrapCount = mPrevTimeWrapCount;
        globalBindings.updateFrameData(cmdList, frameData);
        mPrevWrappedTime = frameData.wrappedTime;
        mPrevTimeWrapCount = frameData.timeWrapCount;

        rhi::PipelineBindPoint bindPoints[] = {
            rhi::PipelineBindPoint::Graphics,
            rhi::PipelineBindPoint::Compute
        };
        for (auto bindPoint : bindPoints)
        {
            cmdList.setBindGroup(
                0,
                bindPoint,
                &globalBindings.getPipelineLayout(),
                &globalBindings.getGlobalDataBindGroup(),
                {}
            );
        }

        rg::ExecuteContext executeContext(*mRenderGraph, mRenderBackend, cmdList, *mSwapchain, mFrameIndex);
        executeContext.setGpuTimer(gpuTiming ? mGpuTimer.get() : nullptr);
        mRenderGraph->execute(executeContext);

        if (!mRenderGraph->hasPresentPass())
        {
            rhi::TextureBarrier barrier;
            barrier.texture = &mSwapchain->getCurrentTextureView()->getTexture();
            barrier.range = mSwapchain->getCurrentTextureView()->getDesc().range;
            barrier.oldState = rhi::ResourceState::Present;
            barrier.newState = rhi::ResourceState::Present;
            cmdList.insertBarriers({}, { &barrier, 1 });
        }

        if (gpuTiming)
            mGpuTimer->endFrame(cmdList);

        if (mTimingCapture) mTimers.record.stop();
        if (mTimingCapture) mTimers.submit.start();

        // submit
        auto& device = mRenderBackend.getDevice();
        uint64_t waitValue = mCurrentFenceValue;
        uint64_t signalValue = mCurrentFenceValue + 1;

        mRenderBackend.getStagingAllocator().commitAllocations(signalValue);

        device.submit(
            &cmdList,
            mFrameFence,
            waitValue,
            mFrameFence,
            signalValue,
            rhi::SubmitFlags::Wait_Swapchain_Image | rhi::SubmitFlags::Signal_Present_Ready
        );
        mCurrentFenceValue = signalValue;
        mLastFenceValues[mFlightIndex] = signalValue;
        if (gpuTiming)
            mGpuTimer->setSubmitTime(mFlightIndex, Timer::nowSeconds());
        if (mTimingCapture) mTimers.submit.stop();

        // present
        rhi::SwapchainStatus presentResult;
        {
            std::optional<ScopedTimer> presentTimer;
            if (mTimingCapture)
                presentTimer.emplace(mTimers.waitPresent);
            presentResult = mSwapchain->present();
        }
        if (presentResult == rhi::SwapchainStatus::Outdated ||
            presentResult == rhi::SwapchainStatus::Suboptimal)
        {
            uint2 newSize = mRenderBackend.getWindow().getFramebufferSize();
            tryResizeSwapchain(newSize);
        }
    }

    RenderTimingSnapshot FrameContext::takeTimingSnapshot()
    {
        RenderTimingSnapshot snapshot;
        snapshot.gpuSupported = mGpuTimer != nullptr;
        snapshot.renderThreadFrames.assign(mRenderThreadFrames.begin(), mRenderThreadFrames.end());
        snapshot.gpuFrames.assign(std::make_move_iterator(mGpuFrames.begin()), std::make_move_iterator(mGpuFrames.end()));
        mRenderThreadFrames.clear();
        mGpuFrames.clear();
        return snapshot;
    }

    void FrameContext::recordRenderThreadTiming(uint32_t frameIndex)
    {
        mTimers.frame.stop();
        mTimers.command.stop();

        const double renderSeconds = mTimers.render.totalSeconds();

        RenderThreadFrameTiming timing;
        timing.frameIndex = frameIndex;
        timing.beginSeconds = mTimers.frame.startSeconds();
        timing.frameMs = toMs(mTimers.frame.totalSeconds());
        timing.prepareMs = toMs(mTimers.command.totalSeconds() - renderSeconds);
        timing.cullMs = toMs(mTimers.cull.totalSeconds());
        timing.recordMs = toMs(mTimers.record.totalSeconds());
        timing.graphBuildMs = toMs(mTimers.graphBuild.totalSeconds());
        timing.graphCompileMs = toMs(mTimers.graphCompile.totalSeconds());
        timing.submitMs = toMs(mTimers.submit.totalSeconds());
        timing.passes = std::move(mPassTimings);
        timing.waitFenceMs = toMs(mTimers.waitFence.totalSeconds());
        timing.waitAcquireMs = toMs(mTimers.waitAcquire.totalSeconds());
        timing.waitPresentMs = toMs(mTimers.waitPresent.totalSeconds());

        for (const TimeSpan& span : mIdleSpans)
            timing.waitCommandsMs += span.durationMs;

        timing.blockedSpans = mIdleSpans;
        for (const TimeSpan& span : mResizeWaitSpans)
        {
            timing.waitFenceMs += span.durationMs;
            timing.blockedSpans.push_back(span);
        }
        for (const Timer* wait : { &mTimers.waitFence, &mTimers.waitAcquire, &mTimers.waitPresent })
        {
            if (wait->totalSeconds() > 0.0)
                timing.blockedSpans.push_back(TimeSpan{ wait->startSeconds(), toMs(wait->totalSeconds()) });
        }
        std::sort(timing.blockedSpans.begin(), timing.blockedSpans.end(), [](const TimeSpan& a, const TimeSpan& b) { return a.beginSeconds < b.beginSeconds; });

        mRenderThreadFrames.push_back(std::move(timing));
        if (mRenderThreadFrames.size() > kMaxTimingFrames)
            mRenderThreadFrames.pop_front();
    }

    void FrameContext::collectGpuTiming()
    {
        if (!mGpuTimer)
            return;

        GpuFrameTiming timing;
        if (!mGpuTimer->collect(mFlightIndex, timing))
            return;

        mGpuFrames.push_back(std::move(timing));
        if (mGpuFrames.size() > kMaxTimingFrames)
            mGpuFrames.pop_front();
    }

    uint2 FrameContext::getSwapchainExtent() const noexcept
    {
        return mSwapchain->getExtent();
    }

    ProxyManager& FrameContext::getProxyManager() noexcept
    {
        return mRenderBackend.getProxyManager();
    }

    MaterialShaderManager& FrameContext::getMaterialShaderManager() noexcept
    {
        return mRenderBackend.getMaterialShaderManager();
    }

    DeferredTaskQueue& FrameContext::getDeferredTaskQueue() noexcept
    {
        return mRenderBackend.getDeferredTaskQueue();
    }

    bool FrameContext::tryResizeSwapchain(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
        {
            return false;
        }

        auto& device = mRenderBackend.getDevice();
        if (mTimingCapture && !mAcquiringSwapchain)
        {
            Timer wait;
            wait.start();
            device.waitIdle();
            wait.stop();
            mResizeWaitSpans.push_back(TimeSpan{ wait.startSeconds(), toMs(wait.totalSeconds()) });
        }
        else
            device.waitIdle();
        mSwapchain->resize(extent.x, extent.y);
        return true;
    }
}
