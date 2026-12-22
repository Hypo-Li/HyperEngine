#include "WorkerThreadPool.h"

#include <algorithm>

namespace hyp
{
    WorkerThreadPool::WorkerThreadPool(uint32_t threadCount)
    {
        if (threadCount == 0)
        {
            uint32_t hwThreads = std::thread::hardware_concurrency();
            threadCount = hwThreads == 0 ? 2u : std::clamp(hwThreads / 2u, 2u, 4u);
        }

        mWorkers.reserve(threadCount);
        for (uint32_t i = 0; i < threadCount; ++i)
        {
            mWorkers.emplace_back(&WorkerThreadPool::workerLoop, this);
        }
    }

    WorkerThreadPool::~WorkerThreadPool()
    {
        shutdown();
    }

    void WorkerThreadPool::shutdown()
    {
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (mStopping)
                return;
            mStopping = true;
        }
        mCondition.notify_all();

        for (std::thread& worker : mWorkers)
        {
            if (worker.joinable())
                worker.join();
        }
        mWorkers.clear();
    }

    void WorkerThreadPool::workerLoop()
    {
        while (true)
        {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mMutex);
                mCondition.wait(lock, [this]() { return mStopping || !mTasks.empty(); });
                if (mStopping && mTasks.empty())
                    return;

                task = std::move(mTasks.front());
                mTasks.pop();
            }
            task();
        }
    }
}
