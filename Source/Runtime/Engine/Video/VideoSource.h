#pragma once
#include <Core/Common/Api.h>
#include <Core/Object/Object.h>

namespace hyp
{
    struct VideoOpenRequest;

    struct VideoMetadata
    {
        uint32_t width = 0;
        uint32_t height = 0;
        double frameRate = 0.0;
        double duration = -1.0;
    };

    template <> HYP_API Type* Reflection::createType<VideoMetadata>();

    class VideoSource : public Object
    {
        REFLECT_CLASS(VideoSource)
    public:
        const VideoMetadata& getMetadata() const noexcept { return mMetadata; }

        void setMetadata(const VideoMetadata& metadata) noexcept { mMetadata = metadata; }

        virtual bool makeOpenRequest(VideoOpenRequest& request) const = 0;

    private:
        VideoMetadata mMetadata;
    };

    template <> HYP_API Type* Reflection::createType<VideoSource>();
}
