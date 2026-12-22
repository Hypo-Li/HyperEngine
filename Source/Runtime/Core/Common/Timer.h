#pragma once
#include <chrono>

namespace hyp
{
    class Timer
    {
    public:
        void start() noexcept
        {
            mStart = Clock::now();
            mRunning = true;
        }

        void stop() noexcept
        {
            if (!mRunning)
                return;

            mTotal += Clock::now() - mStart;
            mRunning = false;
        }

        void reset() noexcept
        {
            mTotal = Clock::duration::zero();
            mRunning = false;
        }

        static double nowSeconds() noexcept
        {
            return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
        }

        double startSeconds() const noexcept
        {
            return std::chrono::duration<double>(mStart.time_since_epoch()).count();
        }

        double totalSeconds() const noexcept
        {
            Clock::duration total = mTotal;
            if (mRunning)
                total += Clock::now() - mStart;
            return std::chrono::duration<double>(total).count();
        }

    private:
        using Clock = std::chrono::steady_clock;

        Clock::time_point mStart;
        Clock::duration mTotal = Clock::duration::zero();
        bool mRunning = false;
    };

    class ScopedTimer
    {
    public:
        explicit ScopedTimer(Timer& timer) noexcept :
            mTimer(timer)
        {
            mTimer.start();
        }

        ~ScopedTimer()
        {
            mTimer.stop();
        }

        ScopedTimer(const ScopedTimer&) = delete;
        ScopedTimer& operator=(const ScopedTimer&) = delete;

    private:
        Timer& mTimer;
    };
}
