#pragma once
#include <Core/Common/Api.h>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <type_traits>
#include <vector>

namespace hyp
{
    class WorkerThreadPool
    {
    public:
        // threadCount 为 0 时按硬件并发数自动选取适量后台线程（默认 2~4 个，避免过度抢占主线程与渲染/物理线程）
        HYP_API explicit WorkerThreadPool(uint32_t threadCount = 0);
        HYP_API ~WorkerThreadPool();

        WorkerThreadPool(const WorkerThreadPool&) = delete;
        WorkerThreadPool& operator=(const WorkerThreadPool&) = delete;
        WorkerThreadPool(WorkerThreadPool&&) = delete;
        WorkerThreadPool& operator=(WorkerThreadPool&&) = delete;

        HYP_API void shutdown();

        uint32_t getThreadCount() const noexcept
        {
            return static_cast<uint32_t>(mWorkers.size());
        }

        template <typename F, typename... Args>
        auto submit(F&& func, Args&&... args) -> std::future<std::invoke_result_t<F, Args...>>
        {
            using ReturnType = std::invoke_result_t<F, Args...>;

            auto task = std::make_shared<std::packaged_task<ReturnType()>>(
                [fn = std::forward<F>(func), ...capturedArgs = std::forward<Args>(args)]() mutable -> ReturnType {
                    return std::invoke(std::move(fn), std::move(capturedArgs)...);
                }
            );
            std::future<ReturnType> future = task->get_future();

            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (mStopping)
                    return {};
                mTasks.emplace([task = std::move(task)]() { (*task)(); });
            }
            mCondition.notify_one();
            return future;
        }

    private:
        void workerLoop();

    private:
        std::vector<std::thread> mWorkers;
        std::queue<std::function<void()>> mTasks;
        std::mutex mMutex;
        std::condition_variable mCondition;
        bool mStopping = false;
    };
}
