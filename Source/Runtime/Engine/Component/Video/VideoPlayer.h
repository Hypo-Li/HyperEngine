#pragma once
#include <Core/Common/Api.h>
#include "../../Framework/Component.h"
#include "../../Video/VideoPlayback.h"

namespace hyp
{
    class VideoPlayer : public Component
    {
        REFLECT_CLASS(VideoPlayer)
    public:
        void setVideoTexture(VideoTexture* texture);
        VideoTexture* getVideoTexture() const noexcept { return mVideoTexture; }

        void setAutoPlay(bool enabled) noexcept { mAutoPlay = enabled; }
        bool getAutoPlay() const noexcept { return mAutoPlay; }

        void setStopOnEndPlay(bool enabled) noexcept { mStopOnEndPlay = enabled; }
        bool getStopOnEndPlay() const noexcept { return mStopOnEndPlay; }

        bool play();
        bool pause();
        bool stop();
        bool seek(double seconds);

        bool setPlaybackRate(double rate);
        double getPlaybackRate() const noexcept { return mPlaybackRate; }

        void setLooping(bool looping) noexcept { mLooping = looping; }
        bool isLooping() const noexcept { return mLooping; }

        double getTime() const noexcept;
        double getDuration() const noexcept;
        VideoPlaybackState getPlaybackState() const noexcept;
        const VideoCapabilities& getCapabilities() const noexcept;

        void onBeginPlay() override;
        void onEndPlay() override;

    protected:
        void onUnregister() override;

    private:
        VideoTexture* mVideoTexture = nullptr;
        bool mAutoPlay = true;
        bool mStopOnEndPlay = true;
        bool mLooping = false;
        double mPlaybackRate = 1.0;
    };

    template <> HYP_API Type* Reflection::createType<VideoPlayer>();
}
