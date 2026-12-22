#pragma once

#include "DotNetAssembly.h"

#include <filesystem>
#include <memory>

namespace hyp
{
    class DotNetRuntime
    {
    public:
        DotNetRuntime();

        ~DotNetRuntime();

        DotNetRuntime(const DotNetRuntime&) = delete;
        DotNetRuntime& operator=(const DotNetRuntime&) = delete;

        DotNetRuntime(DotNetRuntime&&) noexcept;
        DotNetRuntime& operator=(DotNetRuntime&&) noexcept;

        bool initialize(const std::filesystem::path& runtimeConfigPath, DotNetError* error = nullptr);

        bool isInitialized() const noexcept;

        DotNetAssembly loadAssembly(const std::filesystem::path& assemblyPath,
            DotNetError* error = nullptr) const;

    private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
}
