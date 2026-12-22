#pragma once
#include <Core/Common/Api.h>
#include "VideoSource.h"

#include <string>

namespace hyp
{
    class FileVideoSource : public VideoSource
    {
        REFLECT_CLASS(FileVideoSource)
    public:
        const std::string& getFilePath() const noexcept { return mFilePath; }
        void setFilePath(const std::string& value) { mFilePath = value; }

        bool makeOpenRequest(VideoOpenRequest& request) const override;

    private:
        std::string mFilePath;
    };

    template <> HYP_API Type* Reflection::createType<FileVideoSource>();
}
