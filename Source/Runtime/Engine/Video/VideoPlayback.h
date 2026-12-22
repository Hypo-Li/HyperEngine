#pragma once
#include "VideoSource.h"

namespace hyp
{
    class VideoTexture;
    class VideoSystem;

    enum class VideoPlaybackState
    {
        Stopped,
        Opening,
        Playing,
        Paused,
        Buffering,
        Ended,
        Error,
    };

    struct VideoCapabilities
    {
        bool isLive = false;
        bool canPause = false;
        bool canSeek = false;
        bool canSetPlaybackRate = false;
        bool hasDuration = false;
    };

    class VideoPlayback
    {
        friend class VideoSystem;
        friend class VideoTexture;
    public:
        VideoPlayback(const VideoPlayback&) = delete;
        VideoPlayback& operator=(const VideoPlayback&) = delete;

        bool play();
        bool pause();
        bool stop();
        bool seek(double seconds);

        bool setPlaybackRate(double rate);
        double getPlaybackRate() const noexcept { return mPlaybackRate; }

        void setLooping(bool looping) noexcept { mLooping = looping; }
        bool isLooping() const noexcept { return mLooping; }

        double getTime() const noexcept;
        double getDuration() const noexcept { return mMetadata.duration; }
        VideoPlaybackState getState() const noexcept { return mState; }
        const VideoMetadata& getMetadata() const noexcept { return mMetadata; }
        const VideoCapabilities& getCapabilities() const noexcept { return mCapabilities; }

    private:
        explicit VideoPlayback(VideoTexture& texture) noexcept;

        void tick(float deltaTime);

        VideoTexture& mTexture;
        VideoPlaybackState mState = VideoPlaybackState::Stopped;
        VideoMetadata mMetadata;
        VideoCapabilities mCapabilities;
        double mPlaybackRate = 1.0;
        bool mLooping = false;
    };
}
