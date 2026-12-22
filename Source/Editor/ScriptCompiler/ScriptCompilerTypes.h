#pragma once

#include <Core/Common/HString.h>
#include <Engine/Script/ScriptMetadata.h>

#include <filesystem>
#include <string>
#include <vector>

namespace hyp
{
    enum class ScriptDiagnosticSeverity
    {
        Info,
        Warning,
        Error
    };

    struct ScriptCompilerSource
    {
        std::string path;
        std::string source;
        HString assemblyName = "Game";
        std::vector<HString> references;
    };

    struct ScriptCompilerRequest
    {
        std::vector<ScriptCompilerSource> scripts;
        std::vector<std::filesystem::path> metadataReferences;
        std::filesystem::path outputDirectory;
        bool emitDebugSymbols = true;
        bool optimize = false;
    };

    struct ScriptCompilerDiagnostic
    {
        ScriptDiagnosticSeverity severity = ScriptDiagnosticSeverity::Error;
        HString assemblyName;
        std::string id;
        std::string message;
        std::string sourcePath;
        int line = 0;
        int column = 0;
    };

    struct ScriptCompilerOutput
    {
        HString assemblyName;
        std::filesystem::path assemblyPath;
        std::filesystem::path debugSymbolsPath;
    };

    struct ScriptFileMetadata
    {
        std::string path;
        std::vector<ScriptTypeInfo> types;
    };

    struct ScriptCompilerResult
    {
        bool succeeded = false;
        std::vector<ScriptCompilerOutput> outputs;
        std::vector<ScriptCompilerDiagnostic> diagnostics;
        // 每个成功编译的程序集里的每个脚本文件一项, 失败的程序集没有
        std::vector<ScriptFileMetadata> metadata;
        std::string error;
    };
}
