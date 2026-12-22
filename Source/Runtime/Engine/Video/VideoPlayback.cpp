#include "VideoPlayback.h"

namespace hyp
{
    VideoPlayback::VideoPlayback(VideoTexture& texture) noexcept :
        mTexture(texture)
    {
    }

    void VideoPlayback::tick(float)
    {
    }

    bool VideoPlayback::play()
    {
        return false;
    }

    bool VideoPlayback::pause()
    {
        return false;
    }

    bool VideoPlayback::stop()
    {
        return false;
    }

    bool VideoPlayback::seek(double)
    {
        return false;
    }

    bool VideoPlayback::setPlaybackRate(double)
    {
        return false;
    }

    double VideoPlayback::getTime() const noexcept
    {
        return 0.0;
    }
}
