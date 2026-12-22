#include "FileGlobeTileFetcher.h"

#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace hyp
{
    namespace
    {
        std::filesystem::path makePathFromUtf8(const std::string& text)
        {
            return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }
    }

    FileGlobeTileFetcher::FileGlobeTileFetcher(GlobeTileAddressTemplate addressTemplate) :
        mAddressTemplate(std::move(addressTemplate))
    {
    }

    // 文件不存在 → NotFound; 存在但读失败 → Failed; 读成功 → Ok。读完立即回调(同步), 返回无效句柄表示无法取消。
    IGlobeTileFetcher::Handle FileGlobeTileFetcher::fetch(const GlobeTileCoord& coord, Callback callback)
    {
        const std::filesystem::path path = makePathFromUtf8(mAddressTemplate.expand(coord));

        GlobeTileFetchResult result;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec))
        {
            result.status = GlobeTileFetchResult::Status::NotFound;
        }
        else
        {
            std::ifstream stream(path, std::ios::binary | std::ios::ate);
            if (stream)
            {
                const std::streamsize size = stream.tellg();
                stream.seekg(0);
                result.bytes.resize(static_cast<size_t>(size));
                if (stream.read(reinterpret_cast<char*>(result.bytes.data()), size))
                {
                    result.status = GlobeTileFetchResult::Status::Ok;
                }
                else
                {
                    result.bytes.clear();
                    result.status = GlobeTileFetchResult::Status::Failed;
                }
            }
            else
            {
                result.status = GlobeTileFetchResult::Status::Failed;
            }
        }

        callback(std::move(result));
        return kInvalidHandle;
    }

    void FileGlobeTileFetcher::cancel(Handle)
    {
    }

    uint32_t FileGlobeTileFetcher::getMaxConcurrency() const
    {
        return std::numeric_limits<uint32_t>::max();
    }
}
