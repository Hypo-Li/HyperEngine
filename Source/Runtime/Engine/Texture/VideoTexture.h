#pragma once
#include <Core/Common/Api.h>
#include "Texture2D.h"
#include "../Video/VideoPlayback.h"

namespace hyp
{
    class VideoTexture : public Texture2D
    {
        REFLECT_CLASS(VideoTexture)
    public:
        VideoTexture();
        void preDestroy() override;

        void setVideoSource(VideoSource* source);
        VideoSource* getVideoSource() const noexcept { return mVideoSource; }

        VideoPlayback& getPlayback() noexcept { return mPlayback; }
        const VideoPlayback& getPlayback() const noexcept { return mPlayback; }

        void setOutputFormat(PixelFormat format);
        PixelFormat getOutputFormat() const noexcept { return getDescription().format; }

        void setGenerateMips(bool enabled) noexcept { mGenerateMips = enabled; }
        bool getGenerateMips() const noexcept { return mGenerateMips; }

    private:
        VideoSource* mVideoSource = nullptr;
        bool mGenerateMips = true;
        VideoPlayback mPlayback;
    };

    template <> HYP_API Type* Reflection::createType<VideoTexture>();
}
