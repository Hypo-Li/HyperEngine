#pragma once
#include <Core/Common/Api.h>
#include <cstddef>
#include <filesystem>

namespace hyp
{
    // Windows 上映射期间文件不能被删除或覆盖
    class HYP_API MappedFile
    {
    public:
        MappedFile() = default;
        ~MappedFile();

        MappedFile(const MappedFile&) = delete;
        MappedFile& operator=(const MappedFile&) = delete;
        MappedFile(MappedFile&& other) noexcept;
        MappedFile& operator=(MappedFile&& other) noexcept;

        bool open(const std::filesystem::path& path);

        const void* getData() const noexcept
        {
            return mData;
        }

        size_t getSize() const noexcept
        {
            return mSize;
        }

    private:
        void close() noexcept;

    private:
        const void* mData = nullptr;
        size_t mSize = 0;
    };
}
