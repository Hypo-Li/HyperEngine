#pragma once
#include <Core/Common/Api.h>
#include <filesystem>
#include <string>

namespace hyp
{
    class HYP_API DynamicLibrary
    {
    public:
        DynamicLibrary() = default;

        ~DynamicLibrary();

        DynamicLibrary(const DynamicLibrary&) = delete;
        DynamicLibrary& operator=(const DynamicLibrary&) = delete;

        DynamicLibrary(DynamicLibrary&& other) noexcept;
        DynamicLibrary& operator=(DynamicLibrary&& other) noexcept;

        bool load(const std::filesystem::path& path, std::string* error = nullptr);

        void unload() noexcept;

        bool isLoaded() const noexcept
        {
            return mHandle != nullptr;
        }

        void* findSymbol(const char* name) const;

    private:
        void* mHandle = nullptr;
    };
}
