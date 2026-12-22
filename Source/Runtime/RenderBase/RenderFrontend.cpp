#include <RenderBase/RenderFrontend.h>
#include <RenderBase/RenderBackend.h>

namespace hyp
{
    RenderFrontend::RenderFrontend(RenderBackend& backend) :
        mBackend(backend),
        mSamplerProxyCache(*this)
    {

    }

    void RenderFrontend::shutdown()
    {
        mSamplerProxyCache.shutdown();
    }

    void RenderFrontend::drainCallbacks()
    {
        auto barrier = std::make_shared<std::promise<void>>();
        auto completed = barrier->get_future();
        enqueueLambda([barrier](FrameContext&) { barrier->set_value(); });
#ifdef HYP_SINGLE_THREADED_RENDERING
        mBackend.getCommandQueue().executeAll(mBackend.getFrameContext());
#else
        wakeUpRenderThread();
#endif
        completed.wait();
        pollFutures();
        mPendingFutures.clear();
    }

    void RenderFrontend::wakeUpRenderThread()
    {
#ifndef HYP_SINGLE_THREADED_RENDERING
        // 唤醒渲染线程进行消费
        mBackend.wakeUpRenderThread();
#endif
    }

    void RenderFrontend::waitForCommandQueueSpace()
    {
#ifdef HYP_SINGLE_THREADED_RENDERING
        mBackend.getCommandQueue().executeAll(mBackend.getFrameContext());
#else
        Timer blockedTimer;
        {
            ScopedTimer scope(blockedTimer);
            wakeUpRenderThread();
            std::this_thread::yield();
        }
        recordBlockedSpan(blockedTimer);
#endif
    }

    void RenderFrontend::recordBlockedSpan(const Timer& timer)
    {
        constexpr size_t kMaxBlockedSpans = 32;
        constexpr double kMergeGapSeconds = 0.0002;

        const double begin = timer.startSeconds();
        const double seconds = timer.totalSeconds();
        mBlockedTotalSeconds += seconds;
        if (!mBlockedSpans.empty())
        {
            TimeSpan& last = mBlockedSpans.back();
            const double lastEnd = last.beginSeconds + last.durationMs * 1e-3;
            if (begin - lastEnd < kMergeGapSeconds || mBlockedSpans.size() >= kMaxBlockedSpans)
            {
                last.durationMs = static_cast<float>((begin + seconds - last.beginSeconds) * 1e3);
                return;
            }
        }
        mBlockedSpans.push_back(TimeSpan{ begin, static_cast<float>(seconds * 1e3) });
    }

    void RenderFrontend::beginFrame(bool timingCapture)
    {
#ifndef HYP_SINGLE_THREADED_RENDERING
        if (!mFrameSemaphore.try_acquire())
        {
            Timer blockedTimer;
            {
                ScopedTimer scope(blockedTimer);
                mFrameSemaphore.acquire();
            }
            recordBlockedSpan(blockedTimer);
        }
#endif
        pollFutures();
        enqueueLambda(
            [timingCapture](FrameContext& context)
            {
                context.beginFrame(timingCapture);
            }
        );
    }

    void RenderFrontend::endFrame()
    {
#ifdef HYP_SINGLE_THREADED_RENDERING
        enqueueLambda(
            [](FrameContext& context)
            {
                context.endFrame();
            }
        );
        mBackend.getCommandQueue().executeAll(mBackend.getFrameContext());
#else
        // 结束帧时，提交一个命令让渲染线程释放信号量并推进帧索引
        enqueueLambda(
            [this](FrameContext& context)
            {
                context.endFrame();
                mFrameSemaphore.release();
            }
        );
        wakeUpRenderThread();
#endif
    }

    void RenderFrontend::render(float deltaTime)
    {
        enqueueLambda(
            [deltaTime](FrameContext& context)
            {
                context.render(deltaTime);
            }
        );
    }

    MaterialShaderManager& RenderFrontend::getMaterialShaderManager() const noexcept
    {
        return mBackend.getMaterialShaderManager();
    }

    void RenderFrontend::pollFutures()
    {
        auto pending = std::exchange(mPendingFutures, {});
        for (auto& future : pending)
            if (!future())
                mPendingFutures.push_back(std::move(future));
    }

    RenderCommandQueue& RenderFrontend::getCommandQueue() noexcept
    {
        return mBackend.getCommandQueue();
    }

}
