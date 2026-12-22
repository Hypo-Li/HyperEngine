#pragma once
#include <Core/Common/Api.h>
#include "VideoSource.h"

#include <string>

namespace hyp
{
    class StreamVideoSource : public VideoSource
    {
        REFLECT_CLASS(StreamVideoSource)
    public:
        const std::string& getURL() const noexcept { return mURL; }
        void setURL(const std::string& value) { mURL = value; }

        bool makeOpenRequest(VideoOpenRequest& request) const override;

    private:
        std::string mURL;
    };

    template <> HYP_API Type* Reflection::createType<StreamVideoSource>();
}
