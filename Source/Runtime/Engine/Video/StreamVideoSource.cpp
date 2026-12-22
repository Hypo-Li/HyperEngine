#include "StreamVideoSource.h"

namespace hyp
{
    REGISTER_CLASS(StreamVideoSource)

    bool StreamVideoSource::makeOpenRequest(VideoOpenRequest&) const
    {
        return false;
    }

    template <> Type* Reflection::createType<StreamVideoSource>()
    {
        auto c = new TClass<StreamVideoSource, VideoSource>("StreamVideoSource");
        c->setDisplayName("Stream Video Source");
        c->addProperty("URL", &StreamVideoSource::mURL);
        return c;
    }
}
