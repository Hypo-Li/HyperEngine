#include "DynamicLibrary.h"

#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace hyp
{
#ifdef _WIN32
    namespace
    {
        std::string describeError(DWORD code)
        {
            wchar_t* buffer = nullptr;
            const DWORD length = FormatMessageW(
                FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr
            );

            std::string message;
            if (length > 0 && buffer)
            {
                const int size = WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
                message.assign(static_cast<size_t>(size), '\0');
                WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(length), message.data(), size, nullptr, nullptr);
                while (!message.empty() && (message.back() == '\n' || message.back() == '\r' || message.back() == ' '))
                    message.pop_back();
            }
            if (buffer)
                LocalFree(buffer);
            return message + " (error " + std::to_string(code) + ")";
        }
    }
#endif

    DynamicLibrary::~DynamicLibrary()
    {
        unload();
    }

    DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept :
        mHandle(std::exchange(other.mHandle, nullptr))
    {
    }

    DynamicLibrary& DynamicLibrary::operator=(DynamicLibrary&& other) noexcept
    {
        if (this != &other)
        {
            unload();
            mHandle = std::exchange(other.mHandle, nullptr);
        }
        return *this;
    }

    bool DynamicLibrary::load(const std::filesystem::path& path, std::string* error)
    {
        unload();

        const std::filesystem::path absolutePath = std::filesystem::absolute(path);
#ifdef _WIN32
        HMODULE module = LoadLibraryExW(
            absolutePath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
        );
        if (!module)
        {
            if (error)
                *error = describeError(GetLastError());
            return false;
        }
        mHandle = module;
#else
        void* handle = dlopen(absolutePath.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle)
        {
            if (error)
            {
                const char* message = dlerror();
                *error = message ? message : "dlopen failed";
            }
            return false;
        }
        mHandle = handle;
#endif
        return true;
    }

    void DynamicLibrary::unload() noexcept
    {
        if (!mHandle)
            return;
#ifdef _WIN32
        FreeLibrary(static_cast<HMODULE>(mHandle));
#else
        dlclose(mHandle);
#endif
        mHandle = nullptr;
    }

    void* DynamicLibrary::findSymbol(const char* name) const
    {
        if (!mHandle)
            return nullptr;
#ifdef _WIN32
        return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(mHandle), name));
#else
        return dlsym(mHandle, name);
#endif
    }
}
