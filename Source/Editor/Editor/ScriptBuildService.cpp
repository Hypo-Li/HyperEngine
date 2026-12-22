#include "ScriptBuildService.h"

#include <Core/Asset/AssetManager.h>
#include <Core/Common/LogSystem.h>
#include <Platform/Platform.h>
#include <ScriptCompiler/ScriptCompilerCache.h>
#include <ScriptCompiler/ScriptSourceCollector.h>

#include <array>
#include <string_view>

namespace hyp::ed
{
    namespace
    {
        ManagedArtifacts findManagedArtifacts(const std::filesystem::path& executableDir,
            const std::filesystem::path& localDirectory,
            const std::filesystem::path& relativeDirectory,
            std::string_view assemblyName)
        {
            const std::array<std::filesystem::path, 3> roots = {
                executableDir / localDirectory,
                executableDir / relativeDirectory / "Debug" / std::filesystem::path(assemblyName),
                executableDir / relativeDirectory / "Release" / std::filesystem::path(assemblyName)
            };
            for (const std::filesystem::path& root : roots)
            {
                const std::filesystem::path assembly = root / (std::string(assemblyName) + ".dll");
                const std::filesystem::path runtimeConfig = root / (std::string(assemblyName) + ".runtimeconfig.json");
                if (std::filesystem::is_regular_file(assembly) && std::filesystem::is_regular_file(runtimeConfig))
                    return { assembly, runtimeConfig };
            }
            return {};
        }

        void logDiagnostics(const ScriptCompilerResult& result)
        {
            for (const ScriptCompilerDiagnostic& diagnostic : result.diagnostics)
            {
                switch (diagnostic.severity)
                {
                case ScriptDiagnosticSeverity::Error:
                    LOG_ERROR("C# [{}] {}:{}:{} {} {}", diagnostic.assemblyName.toStringView(),
                        diagnostic.sourcePath, diagnostic.line, diagnostic.column,
                        diagnostic.id, diagnostic.message);
                    break;
                case ScriptDiagnosticSeverity::Warning:
                    LOG_WARN("C# [{}] {}:{}:{} {} {}", diagnostic.assemblyName.toStringView(),
                        diagnostic.sourcePath, diagnostic.line, diagnostic.column,
                        diagnostic.id, diagnostic.message);
                    break;
                case ScriptDiagnosticSeverity::Info:
                    LOG_INFO("C# [{}] {}:{}:{} {} {}", diagnostic.assemblyName.toStringView(),
                        diagnostic.sourcePath, diagnostic.line, diagnostic.column,
                        diagnostic.id, diagnostic.message);
                    break;
                }
            }
        }
    }

    ScriptBuildService& ScriptBuildService::get()
    {
        static ScriptBuildService service;
        return service;
    }

    std::filesystem::path ScriptBuildService::getOutputDirectory() const
    {
        return Platform::getExecutableDir() / "Caches" / "Scripts" / "Play";
    }

    bool ScriptBuildService::ensureCompiler()
    {
        const std::filesystem::path executableDir = Platform::getExecutableDir();
        const ManagedArtifacts compilerArtifacts = findManagedArtifacts(executableDir,
            "ScriptCompiler.Managed", "..\\..\\ScriptCompiler", "ScriptCompiler.Managed");
        mRuntimeArtifacts = findManagedArtifacts(executableDir,
            "CSharpBinding", "..\\..\\..\\Runtime\\CSharpBinding", "HyperEngine");
        if (compilerArtifacts.assembly.empty() || mRuntimeArtifacts.assembly.empty())
        {
            LOG_ERROR("C# compilation is unavailable: managed ScriptCompiler or CSharpBinding artifacts were not found.");
            return false;
        }

        if (mCompiler.isInitialized())
            return true;

        DotNetError error;
        if (!mCompiler.initialize(compilerArtifacts.runtimeConfig, compilerArtifacts.assembly, &error))
        {
            LOG_ERROR("Failed to initialize ScriptCompiler: {}", error.message);
            return false;
        }
        return true;
    }

    ScriptBuildResult ScriptBuildService::build(AssetManager& assetManager)
    {
        ScriptBuildResult output;

        ScriptCompilerRequest request;
        request.scripts = ScriptSourceCollector::collect(&assetManager);
        if (request.scripts.empty())
        {
            output.status = ScriptBuildResult::Status::No_Scripts;
            output.compiler.succeeded = true;
            return output;
        }

        if (!ensureCompiler())
            return output;

        request.metadataReferences.push_back(mRuntimeArtifacts.assembly);
        request.outputDirectory = getOutputDirectory();

        const ScriptCompilerCache cache(Platform::getExecutableDir() / "Caches");
        output.compiler = cache.compile(&mCompiler, request);
        logDiagnostics(output.compiler);
        output.status = output.compiler.succeeded
            ? ScriptBuildResult::Status::Succeeded : ScriptBuildResult::Status::Failed;
        return output;
    }
}
