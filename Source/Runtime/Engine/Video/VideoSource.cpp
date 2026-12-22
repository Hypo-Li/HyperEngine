#include "VideoSource.h"

namespace hyp
{
    REGISTER_CLASS(VideoSource)

    template <> Type* Reflection::createType<VideoMetadata>()
    {
        auto s = new TStructure<VideoMetadata>("VideoMetadata");
        s->addProperty("Width", &VideoMetadata::width);
        s->addProperty("Height", &VideoMetadata::height);
        s->addProperty("Frame Rate", &VideoMetadata::frameRate);
        s->addProperty("Duration", &VideoMetadata::duration);
        return s;
    }

    template <> Type* Reflection::createType<VideoSource>()
    {
        auto c = new TClass<VideoSource, Object>("VideoSource");
        c->setDisplayName("Video Source");
        c->addProperty("Metadata", &VideoSource::mMetadata);
        return c;
    }
}
