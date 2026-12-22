#include "ScriptCompilerCache.h"

#include "ScriptAssemblyPlanner.h"
#include "ScriptCompiler.h"
#include "ScriptMetadataJson.h"

#include <Core/Common/DerivedDataCache.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

namespace hyp
{
    namespace
    {
        constexpr uint32_t kMagic = 0x48534331; // HSC1
        constexpr uint32_t kVersion = 1;

        void append(std::vector<uint8_t>& bytes, const void* data, size_t size)
        {
            const size_t oldSize = bytes.size();
            bytes.resize(oldSize + size);
            std::memcpy(bytes.data() + oldSize, data, size);
        }

        void appendString(std::vector<uint8_t>& bytes, std::string_view value)
        {
            const uint32_t size = static_cast<uint32_t>(value.size());
            append(bytes, &size, sizeof(size));
            append(bytes, value.data(), value.size());
        }

        bool read(std::span<const uint8_t> bytes, size_t& cursor, void* output, size_t size)
        {
            if (cursor + size > bytes.size())
                return false;
            std::memcpy(output, bytes.data() + cursor, size);
            cursor += size;
            return true;
        }

        bool readString(std::span<const uint8_t> bytes, size_t& cursor, std::string& output)
        {
            uint32_t size = 0;
            if (!read(bytes, cursor, &size, sizeof(size)) || cursor + size > bytes.size())
                return false;
            output.assign(reinterpret_cast<const char*>(bytes.data() + cursor), size);
            cursor += size;
            return true;
        }

        std::vector<uint8_t> readFile(const std::filesystem::path& path)
        {
            std::ifstream stream(path, std::ios::binary);
            if (!stream)
                return {};
            stream.seekg(0, std::ios::end);
            const size_t size = static_cast<size_t>(stream.tellg());
            stream.seekg(0, std::ios::beg);
            std::vector<uint8_t> bytes(size);
            stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
            return bytes;
        }

        std::string pathText(const std::filesystem::path& path)
        {
            const std::u8string value = path.u8string();
            return { reinterpret_cast<const char*>(value.data()), value.size() };
        }

        void combineText(uint128_t& key, std::string_view value)
        {
            Hash::combine(key, Hash::compute(value, Hash::Algorithm128::xxHash));
        }
    }

    ScriptCompilerCache::ScriptCompilerCache(std::filesystem::path cacheRoot)
        : mCacheRoot(std::move(cacheRoot))
    {
    }

    uint128_t ScriptCompilerCache::makeKey(const ScriptCompilerRequest& request) const
    {
        const ScriptAssemblyPlanResult plan = ScriptAssemblyPlanner::plan(request.scripts);
        uint128_t key = Hash::compute("HyperEngine.ScriptCompilerCache.v1",
            Hash::Algorithm128::xxHash);
        Hash::combine(key, plan.succeeded);
        Hash::combine(key, request.emitDebugSymbols);
        Hash::combine(key, request.optimize);
        if (!plan.succeeded)
        {
            for (const ScriptCompilerSource& script : request.scripts)
            {
                combineText(key, script.path);
                combineText(key, script.source);
                combineText(key, std::string(script.assemblyName.toStringView()));
            }
        }
        for (const ScriptAssemblyPlan& assembly : plan.assemblies)
        {
            Hash::combine(key, assembly.key);
            combineText(key, std::string(assembly.name.toStringView()));
        }
        for (const std::filesystem::path& path : request.metadataReferences)
        {
            combineText(key, pathText(path));
            const std::vector<uint8_t> bytes = readFile(path);
            Hash::combine(key, Hash::compute(bytes.data(), bytes.size(), Hash::Algorithm128::xxHash));
        }
        return key;
    }

    ScriptCompilerResult ScriptCompilerCache::compile(
        ScriptCompiler* compiler, const ScriptCompilerRequest& request) const
    {
        ScriptCompilerResult result;
        if (!compiler)
        {
            result.error = "ScriptCompilerCache received a null compiler.";
            return result;
        }

        const ScriptAssemblyPlanResult plan = ScriptAssemblyPlanner::plan(request.scripts);
        if (!plan.succeeded)
        {
            result.error = plan.error;
            return result;
        }

        std::error_code ec;
        std::filesystem::create_directories(request.outputDirectory, ec);
        if (ec)
        {
            result.error = "Failed to create ScriptCompiler output directory: " + ec.message();
            return result;
        }

        DerivedDataCache cache(mCacheRoot, "Scripts/Assemblies");
        std::map<std::string, uint128_t> dependencyKeys;
        std::map<std::string, std::filesystem::path> dependencyPaths;
        for (const ScriptAssemblyPlan& assembly : plan.assemblies)
        {
            uint128_t key = assembly.key;
            Hash::combine(key, request.emitDebugSymbols);
            Hash::combine(key, request.optimize);
            for (HString reference : assembly.references)
            {
                const std::string dependency = std::string(reference.toStringView());
                if (auto it = dependencyKeys.find(dependency); it != dependencyKeys.end())
                    Hash::combine(key, it->second);
            }
            for (const std::filesystem::path& reference : request.metadataReferences)
            {
                const std::vector<uint8_t> bytes = readFile(reference);
                combineText(key, pathText(reference));
                Hash::combine(key, Hash::compute(bytes.data(), bytes.size(), Hash::Algorithm128::xxHash));
            }
            dependencyKeys[std::string(assembly.name.toStringView())] = key;

            const std::filesystem::path outputDirectory = request.outputDirectory / ".assemblies";
            const std::filesystem::path assemblyPath = outputDirectory /
                (std::string(assembly.name.toStringView()) + ".dll");
            const std::filesystem::path pdbPath = outputDirectory /
                (std::string(assembly.name.toStringView()) + ".pdb");
            bool loadedFromCache = false;
            std::vector<ScriptFileMetadata> metadata;
            if (const std::optional<std::vector<uint8_t>> cached = cache.tryLoad(key))
            {
                size_t cursor = 0;
                uint32_t magic = 0;
                uint32_t version = 0;
                std::string name;
                std::string dll;
                std::string pdb;
                std::string metadataText;
                if (read(*cached, cursor, &magic, sizeof(magic))
                    && read(*cached, cursor, &version, sizeof(version))
                    && magic == kMagic && version == kVersion
                    && readString(*cached, cursor, name)
                    && readString(*cached, cursor, dll)
                    && readString(*cached, cursor, pdb)
                    && readString(*cached, cursor, metadataText)
                    && ScriptMetadataJson::fromText(metadataText, metadata))
                {
                    std::filesystem::create_directories(outputDirectory, ec);
                    std::ofstream dllFile(assemblyPath, std::ios::binary | std::ios::trunc);
                    dllFile.write(dll.data(), static_cast<std::streamsize>(dll.size()));
                    if (!pdb.empty())
                    {
                        std::ofstream pdbFile(pdbPath, std::ios::binary | std::ios::trunc);
                        pdbFile.write(pdb.data(), static_cast<std::streamsize>(pdb.size()));
                    }
                    loadedFromCache = static_cast<bool>(dllFile);
                }
            }

            if (!loadedFromCache)
            {
                ScriptCompilerRequest singleRequest = request;
                singleRequest.scripts = assembly.scripts;
                singleRequest.outputDirectory = outputDirectory;
                singleRequest.metadataReferences = request.metadataReferences;
                for (HString reference : assembly.references)
                {
                    const auto dependency = dependencyPaths.find(std::string(reference.toStringView()));
                    if (dependency != dependencyPaths.end())
                        singleRequest.metadataReferences.push_back(dependency->second);
                }
                const ScriptCompilerResult compiled = compiler->compile(singleRequest);
                result.diagnostics.insert(result.diagnostics.end(), compiled.diagnostics.begin(), compiled.diagnostics.end());
                if (!compiled.succeeded || compiled.outputs.empty())
                {
                    result.error = compiled.error;
                    result.succeeded = false;
                    return result;
                }

                const ScriptCompilerOutput& compiledOutput = compiled.outputs.front();
                const std::vector<uint8_t> dll = readFile(compiledOutput.assemblyPath);
                const std::vector<uint8_t> pdb = compiledOutput.debugSymbolsPath.empty()
                    ? std::vector<uint8_t>{} : readFile(compiledOutput.debugSymbolsPath);
                metadata = compiled.metadata;
                std::vector<uint8_t> bundle;
                append(bundle, &kMagic, sizeof(kMagic));
                append(bundle, &kVersion, sizeof(kVersion));
                appendString(bundle, std::string(assembly.name.toStringView()));
                appendString(bundle, std::string(reinterpret_cast<const char*>(dll.data()), dll.size()));
                appendString(bundle, std::string(reinterpret_cast<const char*>(pdb.data()), pdb.size()));
                appendString(bundle, ScriptMetadataJson::toText(metadata));
                cache.save(key, bundle);
            }

            result.metadata.insert(result.metadata.end(),
                std::make_move_iterator(metadata.begin()), std::make_move_iterator(metadata.end()));

            const std::filesystem::path finalAssemblyPath = request.outputDirectory /
                (std::string(assembly.name.toStringView()) + ".dll");
            std::filesystem::copy_file(assemblyPath, finalAssemblyPath,
                std::filesystem::copy_options::overwrite_existing, ec);
            ScriptCompilerOutput output;
            output.assemblyName = assembly.name;
            output.assemblyPath = finalAssemblyPath;
            if (request.emitDebugSymbols)
            {
                const std::filesystem::path finalPdbPath = request.outputDirectory /
                    (std::string(assembly.name.toStringView()) + ".pdb");
                std::filesystem::copy_file(pdbPath, finalPdbPath,
                    std::filesystem::copy_options::overwrite_existing, ec);
                output.debugSymbolsPath = finalPdbPath;
            }
            result.outputs.push_back(std::move(output));
            dependencyPaths[std::string(assembly.name.toStringView())] = finalAssemblyPath;
        }
        result.succeeded = true;
        return result;
    }
}
