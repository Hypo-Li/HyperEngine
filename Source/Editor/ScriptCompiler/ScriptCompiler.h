#pragma once

#include "ScriptCompilerTypes.h"

#include <DotNetRuntime/DotNetAssembly.h>
#include <DotNetRuntime/DotNetRuntime.h>

#include <filesystem>

namespace hyp
{
    class ScriptCompiler
    {
    public:
        bool initialize(const std::filesystem::path& runtimeConfigPath,
            const std::filesystem::path& managedAssemblyPath, DotNetError* error = nullptr);

        bool isInitialized() const noexcept;

        ScriptCompilerResult compile(const ScriptCompilerRequest& request) const;

    private:
        using CompileFn = int(*)(const char*, const char*);

        DotNetRuntime mRuntime;
        DotNetAssembly mManagedAssembly;
        CompileFn mCompile = nullptr;
    };
}
