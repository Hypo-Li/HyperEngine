#pragma once
#include <Core/Common/Api.h>
#ifndef HYP_SINGLE_THREADED_RENDERING
#include <semaphore>
#endif

#include <chrono>
#include <future>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include <Core/Common/Timer.h>

#include <RenderBase/Profiling/FrameTiming.h>
#include <RenderBase/Proxy/ProxyHandle.h>
#include <RenderBase/RenderCommandQueue.h>
#include <RenderBase/Proxy/SamplerProxy.h>
#include <RenderBase/Shader/Shader.h>

namespace hyp
{
    class RenderBackend;
    class HYP_API RenderFrontend
    {
    public:
        RenderFrontend(RenderBackend& backend);

        void shutdown();
        void drainCallbacks();

        SamplerProxyHandle getOrCreateSamplerProxy(const rhi::SamplerDesc& desc)
        {
            return mSamplerProxyCache.getOrCreate(desc);
        }

        template <typename T>
        void enqueueCommand(T&& command)
        {
            auto& commandQueue = getCommandQueue();
            while (!commandQueue.hasSpaceFor<T>())
            {
                waitForCommandQueueSpace();
            }
            commandQueue.enqueueCommand(std::forward<T>(command));
        }

        template <typename T>
        void enqueueLambda(T&& lambda)
        {
            enqueueCommand(TRenderCommand<T>(std::forward<T>(lambda)));
        }

        void wakeUpRenderThread();

        void beginFrame(bool timingCapture = false);

        void endFrame();

        void render(float deltaTime);

        std::vector<TimeSpan> takeBlockedSpans()
        {
            return std::exchange(mBlockedSpans, {});
        }

        void clearBlockedSpans() noexcept
        {
            mBlockedSpans.clear();
        }

        double blockedTotalSeconds() const noexcept
        {
            return mBlockedTotalSeconds;
        }

        template <typename T, typename Callback>
        void onFutureReady(std::future<T>&& future, Callback&& callback)
        {
            auto sharedFuture = std::make_shared<std::future<T>>(std::move(future));
            mPendingFutures.emplace_back(
                [sharedFuture,
                callback = std::forward<Callback>(callback)]() mutable
                {
                    if (sharedFuture->wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                        return false;

                    try
                    {
                        callback(sharedFuture->get());
                    }
                    catch (const std::future_error&)
                    {
                        // A render-side producer can disappear while an object is being
                        // unregistered. A broken promise simply cancels that result.
                    }
                    return true;
                }
            );
        }

        template <ProxyType PROXY_TYPE>
        TProxyHandle<PROXY_TYPE> allocateProxyHandle() noexcept
        {
            return mProxyHandleAllocator.allocate<PROXY_TYPE>();
        }

        template <ProxyType PROXY_TYPE>
        void freeProxyHandle(TProxyHandle<PROXY_TYPE> handle) noexcept
        {
            mProxyHandleAllocator.free(handle);
        }

        MaterialShaderManager& getMaterialShaderManager() const noexcept;

    private:
        void waitForCommandQueueSpace();
        void recordBlockedSpan(const Timer& timer);
        void pollFutures();
        RenderCommandQueue& getCommandQueue() noexcept;

    private:
        RenderBackend& mBackend;
#ifndef HYP_SINGLE_THREADED_RENDERING
        std::counting_semaphore<kMaxQueuedFrames> mFrameSemaphore{ kMaxQueuedFrames };
#endif
        ProxyHandleAllocator mProxyHandleAllocator;
        SamplerProxyCache mSamplerProxyCache;
        std::vector<std::function<bool()>> mPendingFutures;
        std::vector<TimeSpan> mBlockedSpans;
        double mBlockedTotalSeconds = 0.0;
    };
}
