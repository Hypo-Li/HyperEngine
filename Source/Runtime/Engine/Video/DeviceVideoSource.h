#pragma once
#include <Core/Common/Api.h>
#include "VideoSource.h"

#include <string>

namespace hyp
{
    class DeviceVideoSource : public VideoSource
    {
        REFLECT_CLASS(DeviceVideoSource)
    public:
        const std::string& getPlatform() const noexcept { return mPlatform; }
        void setPlatform(const std::string& value) { mPlatform = value; }

        const std::string& getDeviceId() const noexcept { return mDeviceId; }
        void setDeviceId(const std::string& value) { mDeviceId = value; }

        const std::string& getURL() const noexcept { return mURL; }
        void setURL(const std::string& value) { mURL = value; }

        bool makeOpenRequest(VideoOpenRequest& request) const override;

    private:
        std::string mPlatform;
        std::string mDeviceId;
        std::string mURL;
    };

    template <> HYP_API Type* Reflection::createType<DeviceVideoSource>();
}
