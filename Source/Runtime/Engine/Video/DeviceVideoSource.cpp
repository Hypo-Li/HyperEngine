#include "DeviceVideoSource.h"

namespace hyp
{
    REGISTER_CLASS(DeviceVideoSource)

    bool DeviceVideoSource::makeOpenRequest(VideoOpenRequest&) const
    {
        return false;
    }

    template <> Type* Reflection::createType<DeviceVideoSource>()
    {
        auto c = new TClass<DeviceVideoSource, VideoSource>("DeviceVideoSource");
        c->setDisplayName("Device Video Source");
        c->addProperty("Platform", &DeviceVideoSource::mPlatform);
        c->addProperty("Device ID", &DeviceVideoSource::mDeviceId);
        c->addProperty("URL", &DeviceVideoSource::mURL);
        return c;
    }
}
