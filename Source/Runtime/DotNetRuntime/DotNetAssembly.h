#pragma once

#include "DotNetError.h"

#include <filesystem>
#include <string_view>
#include <type_traits>

namespace hyp
{
    class DotNetRuntime;

    class DotNetAssembly
    {
        friend class DotNetRuntime;
    public:
        DotNetAssembly() = default;

        bool isValid() const noexcept
        {
            return mLoadAssemblyDelegate != nullptr && !mPath.empty();
        }

        const std::filesystem::path& getPath() const noexcept
        {
            return mPath;
        }

        bool getUnmanagedFunctionPointer(std::string_view typeName, std::string_view methodName,
            void** function, DotNetError* error = nullptr) const;

        template <typename T>
            requires std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>
        bool getUnmanagedFunction(std::string_view typeName, std::string_view methodName,
            T& function, DotNetError* error = nullptr) const
        {
            void* pointer = nullptr;
            if (!getUnmanagedFunctionPointer(typeName, methodName, &pointer, error))
            {
                function = nullptr;
                return false;
            }

            function = reinterpret_cast<T>(pointer);
            return true;
        }

    private:
        DotNetAssembly(std::filesystem::path path, void* loadAssemblyDelegate) noexcept;

    private:
        std::filesystem::path mPath;
        void* mLoadAssemblyDelegate = nullptr;
    };
}
