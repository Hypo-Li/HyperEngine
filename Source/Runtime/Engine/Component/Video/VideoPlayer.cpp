#include "VideoPlayer.h"
#include "../../Texture/VideoTexture.h"

namespace hyp
{
    REGISTER_CLASS(VideoPlayer)

    void VideoPlayer::setVideoTexture(VideoTexture* texture)
    {
        mVideoTexture = texture;
    }

    bool VideoPlayer::play()
    {
        return false;
    }

    bool VideoPlayer::pause()
    {
        return false;
    }

    bool VideoPlayer::stop()
    {
        return false;
    }

    bool VideoPlayer::seek(double)
    {
        return false;
    }

    bool VideoPlayer::setPlaybackRate(double)
    {
        return false;
    }

    double VideoPlayer::getTime() const noexcept
    {
        return 0.0;
    }

    double VideoPlayer::getDuration() const noexcept
    {
        return -1.0;
    }

    VideoPlaybackState VideoPlayer::getPlaybackState() const noexcept
    {
        return VideoPlaybackState::Stopped;
    }

    const VideoCapabilities& VideoPlayer::getCapabilities() const noexcept
    {
        static const VideoCapabilities capabilities;
        return capabilities;
    }

    void VideoPlayer::onBeginPlay()
    {
    }

    void VideoPlayer::onEndPlay()
    {
    }

    void VideoPlayer::onUnregister()
    {
    }

    template <> Type* Reflection::createType<VideoPlayer>()
    {
        auto c = new TClass<VideoPlayer, Component>("VideoPlayer");
        c->setDisplayName("Video Player");
        c->addProperty("Video Texture", &VideoPlayer::mVideoTexture)->addAttribute(attr::AssetPicker{})->setCustomSetter(&VideoPlayer::setVideoTexture);
        c->addProperty("Auto Play", &VideoPlayer::mAutoPlay);
        c->addProperty("Stop On End Play", &VideoPlayer::mStopOnEndPlay);
        c->addProperty("Looping", &VideoPlayer::mLooping);
        c->addProperty("Playback Rate", &VideoPlayer::mPlaybackRate);
        return c;
    }
}
