#pragma once

#include <ScriptCompiler/ScriptCompiler.h>
#include <ScriptCompiler/ScriptCompilerTypes.h>

#include <filesystem>

namespace hyp
{
    class AssetManager;
}

namespace hyp::ed
{
    struct ManagedArtifacts
    {
        std::filesystem::path assembly;
        std::filesystem::path runtimeConfig;
    };

    struct ScriptBuildResult
    {
        enum class Status
        {
            Unavailable,
            No_Scripts,
            Failed,
            Succeeded,
        };

        Status status = Status::Unavailable;
        ScriptCompilerResult compiler;
    };

    class ScriptBuildService
    {
    public:
        static ScriptBuildService& get();

        ScriptBuildResult build(AssetManager& assetManager);

        const ManagedArtifacts& getRuntimeArtifacts() const noexcept
        {
            return mRuntimeArtifacts;
        }

        std::filesystem::path getOutputDirectory() const;

    private:
        bool ensureCompiler();

    private:
        ScriptCompiler mCompiler;
        ManagedArtifacts mRuntimeArtifacts;
    };
}
