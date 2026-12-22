#include "FileVideoSource.h"

namespace hyp
{
    REGISTER_CLASS(FileVideoSource)

    bool FileVideoSource::makeOpenRequest(VideoOpenRequest&) const
    {
        return false;
    }

    template <> Type* Reflection::createType<FileVideoSource>()
    {
        auto c = new TClass<FileVideoSource, VideoSource>("FileVideoSource");
        c->setDisplayName("File Video Source");
        c->addProperty("File Path", &FileVideoSource::mFilePath);
        return c;
    }
}
