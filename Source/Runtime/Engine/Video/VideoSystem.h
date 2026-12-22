#pragma once
#include <vector>

namespace hyp
{
    class VideoPlayback;

    // 播放实例由纹理持有，注册、注销与调度均在逻辑线程执行。
    class VideoSystem
    {
    public:
        VideoSystem() = default;
        ~VideoSystem();

        VideoSystem(const VideoSystem&) = delete;
        VideoSystem& operator=(const VideoSystem&) = delete;

        void initialize() noexcept;
        void shutdown() noexcept;

        bool registerPlayback(VideoPlayback& playback);
        void unregisterPlayback(VideoPlayback& playback) noexcept;
        void tick(float deltaTime);

    private:
        std::vector<VideoPlayback*> mPlaybacks;
        bool mInitialized = false;
        bool mTicking = false;
    };
}
