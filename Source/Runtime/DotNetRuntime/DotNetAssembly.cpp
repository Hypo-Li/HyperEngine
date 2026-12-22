#include "DotNetAssembly.h"

#include <coreclr_delegates.h>
#include <hostfxr.h>

#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace hyp
{
    namespace
    {
        std::basic_string<char_t> toHostString(std::string_view value)
        {
#ifdef _WIN32
            if (value.empty())
                return {};

            const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                static_cast<int>(value.size()), nullptr, 0);
            if (size <= 0)
                return {};

            std::wstring result(static_cast<size_t>(size), L'\0');
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                static_cast<int>(value.size()), result.data(), size);
            return result;
#else
            return std::string(value);
#endif
        }

        void setError(DotNetError* error, DotNetErrorCode code, int32_t nativeCode, std::string message)
        {
            if (!error)
                return;
            error->code = code;
            error->nativeCode = nativeCode;
            error->message = std::move(message);
        }
    }

    DotNetAssembly::DotNetAssembly(std::filesystem::path path, void* loadAssemblyDelegate) noexcept
        : mPath(std::move(path)), mLoadAssemblyDelegate(loadAssemblyDelegate)
    {
    }

    bool DotNetAssembly::getUnmanagedFunctionPointer(std::string_view typeName, std::string_view methodName,
        void** function, DotNetError* error) const
    {
        if (error)
            error->clear();
        if (function)
            *function = nullptr;

        if (!isValid() || !function)
        {
            setError(error, DotNetErrorCode::Runtime_Not_Initialized, 0,
                "The .NET assembly is not associated with an initialized runtime.");
            return false;
        }

        const std::basic_string<char_t> managedType = toHostString(typeName);
        const std::basic_string<char_t> managedMethod = toHostString(methodName);
        if (managedType.empty() || managedMethod.empty())
        {
            setError(error, DotNetErrorCode::Managed_Function_Load_Failed, 0,
                "Managed type and method names must be valid non-empty UTF-8 strings.");
            return false;
        }

        auto loadAssembly = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(mLoadAssemblyDelegate);
        const int32_t result = loadAssembly(mPath.c_str(), managedType.c_str(), managedMethod.c_str(),
            UNMANAGEDCALLERSONLY_METHOD, nullptr, function);
        if (result < 0 || !*function)
        {
            setError(error, DotNetErrorCode::Managed_Function_Load_Failed, result,
                "Failed to load unmanaged entry point '" + std::string(typeName) + "."
                + std::string(methodName) + "' from '" + mPath.string() + "'.");
            return false;
        }
        return true;
    }
}
