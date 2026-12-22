#include "MappedFile.h"

#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hyp
{
    MappedFile::~MappedFile()
    {
        close();
    }

    MappedFile::MappedFile(MappedFile&& other) noexcept :
        mData(std::exchange(other.mData, nullptr)),
        mSize(std::exchange(other.mSize, 0))
    {
    }

    MappedFile& MappedFile::operator=(MappedFile&& other) noexcept
    {
        if (this != &other)
        {
            close();
            mData = std::exchange(other.mData, nullptr);
            mSize = std::exchange(other.mSize, 0);
        }
        return *this;
    }

    bool MappedFile::open(const std::filesystem::path& path)
    {
        close();
#ifdef _WIN32
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;

        LARGE_INTEGER fileSize;
        if (!GetFileSizeEx(file, &fileSize) || fileSize.QuadPart <= 0)
        {
            CloseHandle(file);
            return false;
        }

        HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        CloseHandle(file);
        if (!mapping)
            return false;

        void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
        CloseHandle(mapping);
        if (!view)
            return false;

        mData = view;
        mSize = static_cast<size_t>(fileSize.QuadPart);
        return true;
#elif defined(__linux__)
        int file = ::open(path.c_str(), O_RDONLY);
        if (file < 0)
            return false;

        struct stat fileStat;
        if (fstat(file, &fileStat) != 0 || fileStat.st_size <= 0)
        {
            ::close(file);
            return false;
        }

        void* view = mmap(nullptr, static_cast<size_t>(fileStat.st_size), PROT_READ, MAP_PRIVATE, file, 0);
        ::close(file);
        if (view == MAP_FAILED)
            return false;

        mData = view;
        mSize = static_cast<size_t>(fileStat.st_size);
        return true;
#else
        return false;
#endif
    }

    void MappedFile::close() noexcept
    {
        if (!mData)
            return;
#ifdef _WIN32
        UnmapViewOfFile(mData);
#elif defined(__linux__)
        munmap(const_cast<void*>(mData), mSize);
#endif
        mData = nullptr;
        mSize = 0;
    }
}
