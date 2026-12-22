#include "VideoSystem.h"
#include "VideoPlayback.h"

#include <algorithm>

namespace hyp
{
    VideoSystem::~VideoSystem()
    {
        shutdown();
    }

    void VideoSystem::initialize() noexcept
    {
        if (!mTicking)
            mInitialized = true;
    }

    void VideoSystem::shutdown() noexcept
    {
        mInitialized = false;
        mPlaybacks.clear();
    }

    bool VideoSystem::registerPlayback(VideoPlayback& playback)
    {
        if (!mInitialized)
            return false;

        if (std::find(mPlaybacks.begin(), mPlaybacks.end(), &playback) == mPlaybacks.end())
            mPlaybacks.push_back(&playback);
        return true;
    }

    void VideoSystem::unregisterPlayback(VideoPlayback& playback) noexcept
    {
        auto it = std::find(mPlaybacks.begin(), mPlaybacks.end(), &playback);
        if (it == mPlaybacks.end())
            return;
        if (mTicking)
            *it = nullptr;
        else
            mPlaybacks.erase(it);
    }

    void VideoSystem::tick(float deltaTime)
    {
        if (!mInitialized || mTicking || mPlaybacks.empty())
            return;

        // 回调可能销毁其他实例或追加新实例。遍历期间保留空位，新注册的实例从下一帧开始更新。
        mTicking = true;
        const size_t count = mPlaybacks.size();
        for (size_t i = 0; i < count && mInitialized; ++i)
        {
            if (VideoPlayback* playback = mPlaybacks[i])
                playback->tick(deltaTime);
        }
        mTicking = false;
        std::erase(mPlaybacks, nullptr);
    }
}
