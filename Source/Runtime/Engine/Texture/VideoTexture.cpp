#include "VideoTexture.h"
#include "../Context.h"
#include "../Video/VideoSystem.h"

namespace hyp
{
    REGISTER_CLASS(VideoTexture)

    VideoTexture::VideoTexture() :
        mPlayback(*this)
    {
        initialize(1, 1, PixelFormat::RGBA8_UNORM, 1);
        setSRGB(true);
    }

    void VideoTexture::preDestroy()
    {
        Context::get().getVideoSystem().unregisterPlayback(mPlayback);
        Texture2D::preDestroy();
    }

    void VideoTexture::setVideoSource(VideoSource* source)
    {
        mVideoSource = source;
    }

    void VideoTexture::setOutputFormat(PixelFormat)
    {
    }

    template <> Type* Reflection::createType<VideoTexture>()
    {
        auto c = new TClass<VideoTexture, Texture2D>("VideoTexture");
        c->setDisplayName("Video Texture");
        c->addProperty("Video Source", &VideoTexture::mVideoSource)->addAttribute(attr::AssetPicker{})->setCustomSetter(&VideoTexture::setVideoSource);
        c->addProperty("Generate Mips", &VideoTexture::mGenerateMips);
        return c;
    }
}
