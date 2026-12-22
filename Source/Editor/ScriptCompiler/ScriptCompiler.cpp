#include "ScriptCompiler.h"
#include "ScriptMetadataJson.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <unordered_set>

namespace hyp
{
    namespace
    {
        using json = nlohmann::json;

        std::string toString(HString value)
        {
            return std::string(value.toStringView());
        }

        std::string toUtf8(const std::filesystem::path& path)
        {
            const std::u8string value = path.u8string();
            return { reinterpret_cast<const char*>(value.data()), value.size() };
        }

        ScriptDiagnosticSeverity parseSeverity(const std::string& value)
        {
            if (value == "info")
                return ScriptDiagnosticSeverity::Info;
            if (value == "warning")
                return ScriptDiagnosticSeverity::Warning;
            return ScriptDiagnosticSeverity::Error;
        }
    }

    bool ScriptCompiler::initialize(const std::filesystem::path& runtimeConfigPath,
        const std::filesystem::path& managedAssemblyPath, DotNetError* error)
    {
        mCompile = nullptr;
        mManagedAssembly = {};

        if (!mRuntime.initialize(runtimeConfigPath, error))
            return false;

        mManagedAssembly = mRuntime.loadAssembly(managedAssemblyPath, error);
        if (!mManagedAssembly.isValid())
            return false;

        return mManagedAssembly.getUnmanagedFunction(
            "HyperEngine.ScriptCompiler.CompilerBridge, ScriptCompiler.Managed",
            "Compile", mCompile, error);
    }

    bool ScriptCompiler::isInitialized() const noexcept
    {
        return mCompile != nullptr;
    }

    ScriptCompilerResult ScriptCompiler::compile(const ScriptCompilerRequest& request) const
    {
        ScriptCompilerResult result;
        if (!isInitialized())
        {
            result.error = "ScriptCompiler has not been initialized.";
            return result;
        }
        if (request.outputDirectory.empty())
        {
            result.error = "ScriptCompiler output directory is empty.";
            return result;
        }

        std::error_code ec;
        std::filesystem::create_directories(request.outputDirectory, ec);
        if (ec)
        {
            result.error = "Failed to create ScriptCompiler output directory: " + ec.message();
            return result;
        }

        json document;
        document["outputDirectory"] = toUtf8(std::filesystem::absolute(request.outputDirectory));
        document["emitDebugSymbols"] = request.emitDebugSymbols;
        document["optimize"] = request.optimize;
        document["metadataReferences"] = json::array();
        for (const std::filesystem::path& reference : request.metadataReferences)
            document["metadataReferences"].push_back(toUtf8(std::filesystem::absolute(reference)));

        document["scripts"] = json::array();
        for (const ScriptCompilerSource& script : request.scripts)
        {
            json item;
            item["path"] = script.path;
            item["source"] = script.source;
            item["assemblyName"] = script.assemblyName.empty() ? "Game" : toString(script.assemblyName);
            item["references"] = json::array();
            for (HString reference : script.references)
                item["references"].push_back(toString(reference));
            document["scripts"].push_back(std::move(item));
        }

        const std::filesystem::path requestPath = request.outputDirectory / "ScriptCompiler.request.json";
        const std::filesystem::path resultPath = request.outputDirectory / "ScriptCompiler.result.json";
        {
            std::ofstream stream(requestPath, std::ios::binary | std::ios::trunc);
            if (!stream)
            {
                result.error = "Failed to write ScriptCompiler request.";
                return result;
            }
            stream << document.dump();
        }

        const std::string requestPathUtf8 = toUtf8(requestPath);
        const std::string resultPathUtf8 = toUtf8(resultPath);
        const int nativeResult = mCompile(requestPathUtf8.c_str(), resultPathUtf8.c_str());
        std::ifstream stream(resultPath, std::ios::binary);
        if (!stream)
        {
            result.error = "Managed ScriptCompiler returned " + std::to_string(nativeResult)
                + " without producing a result file.";
            return result;
        }

        try
        {
            json compiled = json::parse(stream);
            result.succeeded = compiled.value("succeeded", false);
            result.error = compiled.value("error", std::string{});
            for (const json& item : compiled.value("outputs", json::array()))
            {
                ScriptCompilerOutput output;
                output.assemblyName = HString(item.value("assemblyName", std::string{}));
                output.assemblyPath = item.value("assemblyPath", std::string{});
                output.debugSymbolsPath = item.value("debugSymbolsPath", std::string{});
                result.outputs.push_back(std::move(output));
            }
            result.metadata = ScriptMetadataJson::fromJson(compiled.value("metadata", json::array()));
            for (const json& item : compiled.value("diagnostics", json::array()))
            {
                ScriptCompilerDiagnostic diagnostic;
                diagnostic.severity = parseSeverity(item.value("severity", std::string{"error"}));
                diagnostic.assemblyName = HString(item.value("assemblyName", std::string{}));
                diagnostic.id = item.value("id", std::string{});
                diagnostic.message = item.value("message", std::string{});
                diagnostic.sourcePath = item.value("sourcePath", std::string{});
                diagnostic.line = item.value("line", 0);
                diagnostic.column = item.value("column", 0);
                result.diagnostics.push_back(std::move(diagnostic));
            }
        }
        catch (const std::exception& exception)
        {
            result.succeeded = false;
            result.error = std::string("Failed to parse ScriptCompiler result: ") + exception.what();
        }
        return result;
    }
}
