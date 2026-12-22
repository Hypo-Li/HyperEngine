#include "SlangShaderCompiler.h"

#include <Core/Common/LogSystem.h>

#include <slang.h>
#include <slang-com-ptr.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <regex>
#include <span>
#include <string_view>
#include <unordered_map>

using namespace slang;
using namespace Slang;

namespace hyp
{
    // 多线程共用同一个 IGlobalSession 并发编译会堆损坏, 所有 Slang 调用经此互斥量串行化
    static std::mutex sSlangMutex;

    static ComPtr<IGlobalSession> getGlobalSession()
    {
        static ComPtr<IGlobalSession> globalSession;
        if (!globalSession)
        {
            createGlobalSession(globalSession.writeRef());
        }
        return globalSession;
    }

    static const char* getSpirvProfile(const rhi::ShaderCompileTarget& target)
    {
        assert(target.codeFormat == rhi::ShaderCodeFormat::Spirv);

        if (target.majorVersion == 1)
        {
            switch (target.minorVersion)
            {
            case 0: return "spirv_1_0";
            case 3: return "spirv_1_3";
            case 5: return "spirv_1_5";
            case 6: return "spirv_1_6";
            }
        }

        LOG_ERROR("Unsupported SPIR-V target version {}.{}", target.majorVersion, target.minorVersion);
        assert(false && "Unsupported SPIR-V target version");
        return "spirv_1_0";
    }

    namespace
    {
        enum class SpirvOp : uint32_t
        {
            OpImageSampleImplicitLod = 87,
            OpImageSampleDrefImplicitLod = 89,
            OpImageSampleProjImplicitLod = 91,
            OpImageSampleProjDrefImplicitLod = 93,
            OpImageQueryLod = 105,
            OpDPdx = 207,
            OpDPdy = 208,
            OpFwidth = 209,
            OpDPdxFine = 210,
            OpDPdyFine = 211,
            OpFwidthFine = 212,
            OpDPdxCoarse = 213,
            OpDPdyCoarse = 214,
            OpFwidthCoarse = 215,
            OpImageSparseSampleImplicitLod = 305,
            OpImageSparseSampleDrefImplicitLod = 307,
            OpImageSparseSampleProjImplicitLod = 309,
            OpImageSparseSampleProjDrefImplicitLod = 311,
            OpGroupNonUniformQuadBroadcast = 342,
            OpGroupNonUniformQuadSwap = 343,
        };

        // 无法解析的二进制按"使用了"处理
        bool spirvUsesImplicitDerivatives(std::span<const uint8_t> spirv)
        {
            constexpr uint32_t kSpirvMagic = 0x07230203;
            constexpr size_t kHeaderWordCount = 5;

            const size_t wordCount = spirv.size() / sizeof(uint32_t);
            const auto wordAt = [&spirv](size_t index)
            {
                uint32_t word;
                std::memcpy(&word, spirv.data() + index * sizeof(uint32_t), sizeof(word));
                return word;
            };
            if (wordCount < kHeaderWordCount || wordAt(0) != kSpirvMagic)
                return true;

            for (size_t index = kHeaderWordCount; index < wordCount;)
            {
                const uint32_t instruction = wordAt(index);
                const uint32_t length = instruction >> 16;
                if (length == 0)
                    return true;

                switch (static_cast<SpirvOp>(instruction & 0xFFFFu))
                {
                case SpirvOp::OpImageSampleImplicitLod:
                case SpirvOp::OpImageSampleDrefImplicitLod:
                case SpirvOp::OpImageSampleProjImplicitLod:
                case SpirvOp::OpImageSampleProjDrefImplicitLod:
                case SpirvOp::OpImageQueryLod:
                case SpirvOp::OpDPdx:
                case SpirvOp::OpDPdy:
                case SpirvOp::OpFwidth:
                case SpirvOp::OpDPdxFine:
                case SpirvOp::OpDPdyFine:
                case SpirvOp::OpFwidthFine:
                case SpirvOp::OpDPdxCoarse:
                case SpirvOp::OpDPdyCoarse:
                case SpirvOp::OpFwidthCoarse:
                case SpirvOp::OpImageSparseSampleImplicitLod:
                case SpirvOp::OpImageSparseSampleDrefImplicitLod:
                case SpirvOp::OpImageSparseSampleProjImplicitLod:
                case SpirvOp::OpImageSparseSampleProjDrefImplicitLod:
                case SpirvOp::OpGroupNonUniformQuadBroadcast:
                case SpirvOp::OpGroupNonUniformQuadSwap:
                    return true;
                default:
                    break;
                }
                index += length;
            }
            return false;
        }
    }

    // TODO: 等 vendor 的 Slang 版本原生支持 [[vk::push_constant]] 到 WGSL `immediate` 地址空间
    // (见 gpuweb PR #5423)的翻译之后, 删掉这个函数和调用点。现在 Slang 吐出来的是一个没有
    // @group/@binding 的裸 var<uniform>, WGSL 规范要求资源变量必须带这两个属性, Dawn 编译期
    // 直接报 "resource variables require '@group' and '@binding' attributes"。
    // CompilePassShader.cmake 对预编译的 PassShader 已经做了同样的字符串替换(把这一条声明patch
    // 成 var<immediate>), 这里是运行时编译材质 shader(Opaque/Translucent 等)时的等价实现,
    // 按材质源码里 [[vk::push_constant]] 声明的字段名做定点替换, 不是无差别的全局文本替换。
    static std::string patchPushConstantForWgsl(const char* source, std::string wgslText)
    {
        static const std::regex kPushConstantDeclRegex(
            R"(\[\[vk::push_constant\]\][ \t\r\n]*[A-Za-z_][A-Za-z0-9_]*[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*;)"
        );
        std::cmatch declMatch;
        if (!std::regex_search(source, declMatch, kPushConstantDeclRegex))
            return wgslText;

        std::string pushConstantName = declMatch[1].str();
        std::regex uniformDeclRegex("var<uniform> (" + pushConstantName + "_[0-9]+) :");
        wgslText = std::regex_replace(wgslText, uniformDeclRegex, "var<immediate> $1 :");
        return "requires immediate_address_space;\n" + wgslText;
    }

    // Slang 的 WGSL 后端把这些 [format(...)] storage texture 降级成 rgba32float, 和 bind group layout
    // 里的真实格式对不上, Dawn 会拒绝创建管线; CompilePassShader.cmake 对预编译的 PassShader 做了同样
    // 的修正, 这里按模板源码里声明的变量名定点替换
    static std::string patchStorageTextureFormatsForWgsl(const char* source, std::string wgslText)
    {
        static const std::unordered_map<std::string, std::string> kFormats = {
            { "r8", "r8unorm" },
            { "rg8", "rg8unorm" },
            { "r8ui", "r8uint" },
            { "r16", "r16unorm" },
            { "r16f", "r16float" },
            { "rgba16", "rgba16unorm" },
            { "rgb10_a2", "rgb10a2unorm" },
            { "r11f_g11f_b10f", "rg11b10ufloat" },
        };
        static const std::regex kStorageTextureDeclRegex(
            R"re(\[format\("([a-z0-9_]+)"\)\][ \t\r\n]*WTexture2D<[^>]*>[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*;)re"
        );

        const std::string sourceText(source);
        for (auto it = std::sregex_iterator(sourceText.begin(), sourceText.end(), kStorageTextureDeclRegex);
            it != std::sregex_iterator(); ++it)
        {
            const auto format = kFormats.find((*it)[1].str());
            if (format == kFormats.end())
                continue;

            const std::regex textureDeclRegex("(var " + (*it)[2].str() + "_[0-9]+ : texture_storage_[^<]+)<[^,>]+,");
            wgslText = std::regex_replace(wgslText, textureDeclRegex, "$1<" + format->second + ",");
        }
        return wgslText;
    }

    // Dawn 对 quadSwap 做静态 subgroup 一致性分析, 数据相关的分支后面的 quad 通信会被拒绝
    static std::string patchSubgroupUniformityForWgsl(std::string wgslText)
    {
        if (wgslText.find("quadSwap") == std::string::npos)
            return wgslText;
        return "diagnostic(off, subgroup_uniformity);\n" + wgslText;
    }

    // 占位 location 必须和 Defines.slang 里 PRIMITIVE_ID 的 TEXCOORD 序号一致
    static constexpr std::string_view kPrimitiveIdPlaceholder = "@location(15)";

    static std::string patchPrimitiveIdForWgsl(std::string wgslText)
    {
        size_t placeholderPos = wgslText.find(kPrimitiveIdPlaceholder);
        if (placeholderPos == std::string::npos)
            return wgslText;

        if (wgslText.find(kPrimitiveIdPlaceholder, placeholderPos + kPrimitiveIdPlaceholder.size()) != std::string::npos)
        {
            LOG_ERROR("WGSL contains more than one primitive id placeholder, patch skipped");
            return wgslText;
        }

        static constexpr std::string_view kFlatInterpolation = "@interpolate(flat) ";
        size_t replaceBegin = placeholderPos;
        if (placeholderPos >= kFlatInterpolation.size() &&
            std::string_view(wgslText).substr(placeholderPos - kFlatInterpolation.size(), kFlatInterpolation.size()) == kFlatInterpolation)
        {
            replaceBegin = placeholderPos - kFlatInterpolation.size();
        }

        wgslText.replace(replaceBegin, placeholderPos + kPrimitiveIdPlaceholder.size() - replaceBegin, "@builtin(primitive_index)");
        return "enable primitive_index;\n" + wgslText;
    }

    // 上面几个补丁靠扫描源码找声明, 而声明可能在被 #include 的文件里, 所以把模块实际依赖的文件也并进来
    static std::string collectSourceWithDependencies(IModule* module, const char* source, const char* fileName)
    {
        std::string text(source);
        for (SlangInt32 i = 0; i < module->getDependencyFileCount(); ++i)
        {
            const char* path = module->getDependencyFilePath(i);
            if (std::string_view(path) == fileName)
                continue;

            std::ifstream file(path, std::ios::binary);
            text += '\n';
            text.append(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        return text;
    }

    static std::optional<IShaderCompiler::ShaderStage> toShaderStage(SlangStage stage)
    {
        switch (stage)
        {
        case SLANG_STAGE_VERTEX: return IShaderCompiler::ShaderStage::Vertex;
        case SLANG_STAGE_FRAGMENT: return IShaderCompiler::ShaderStage::Fragment;
        case SLANG_STAGE_COMPUTE: return IShaderCompiler::ShaderStage::Compute;
        case SLANG_STAGE_AMPLIFICATION: return IShaderCompiler::ShaderStage::Task;
        case SLANG_STAGE_MESH: return IShaderCompiler::ShaderStage::Mesh;
        default: return std::nullopt;
        }
    }

    // renameToMain 为 true 时把每个入口改名为 main, WGSL 需要这样
    static std::vector<IShaderCompiler::CompiledStage> compileDefinedEntryPoints(ISession* session, IModule* module, bool renameToMain)
    {
        if (module->getDefinedEntryPointCount() == 0)
        {
            LOG_ERROR("Module {} defines no [shader(...)] entry point", module->getName());
            return {};
        }

        std::vector<IShaderCompiler::CompiledStage> result;
        for (SlangInt32 i = 0; i < module->getDefinedEntryPointCount(); ++i)
        {
            ComPtr<IEntryPoint> entryPoint;
            module->getDefinedEntryPoint(i, entryPoint.writeRef());

            ComPtr<IComponentType> target(entryPoint.get());
            if (renameToMain)
            {
                ComPtr<IComponentType> renamedEntryPoint;
                entryPoint->renameEntryPoint("main", renamedEntryPoint.writeRef());
                target = renamedEntryPoint;
            }

            ComPtr<IBlob> diagnosticBlob;
            IComponentType* components[] = { module, target };
            ComPtr<IComponentType> program;
            session->createCompositeComponentType(components, std::size(components), program.writeRef(), diagnosticBlob.writeRef());
            if (!program)
            {
                if (diagnosticBlob && diagnosticBlob->getBufferSize() > 0)
                {
                    LOG_ERROR("{}", (const char*)diagnosticBlob->getBufferPointer());
                }
                return {};
            }

            EntryPointReflection* entryPointLayout = program->getLayout()->getEntryPointByIndex(0);
            const std::optional<IShaderCompiler::ShaderStage> stage = toShaderStage(entryPointLayout->getStage());
            if (!stage)
            {
                LOG_ERROR("Unsupported shader stage {} on entry point {}", static_cast<int>(entryPointLayout->getStage()), entryPointLayout->getName());
                return {};
            }
            if (std::any_of(result.begin(), result.end(), [&](const IShaderCompiler::CompiledStage& compiled) { return compiled.stage == *stage; }))
            {
                LOG_ERROR("Entry point {} duplicates a shader stage already defined by the same module", entryPointLayout->getName());
                return {};
            }

            diagnosticBlob.setNull();
            ComPtr<IBlob> codeBlob;
            if (SLANG_FAILED(program->getEntryPointCode(0, 0, codeBlob.writeRef(), diagnosticBlob.writeRef())))
            {
                if (diagnosticBlob && diagnosticBlob->getBufferSize() > 0)
                {
                    LOG_ERROR("{}", (const char*)diagnosticBlob->getBufferPointer());
                }
                return {};
            }

            const uint8_t* begin = static_cast<const uint8_t*>(codeBlob->getBufferPointer());
            result.push_back({ *stage, std::vector<uint8_t>(begin, begin + codeBlob->getBufferSize()) });
        }
        return result;
    }

    std::vector<IShaderCompiler::CompiledStage> SlangShaderCompiler::compileToSpirvs(
        const char* name,
        const char* source,
        const char* fileName,
        const std::filesystem::path& shaderDir,
        const rhi::ShaderCompileTarget& target,
        std::span<const ShaderMacro> macros,
        bool optimize,
        bool withDebugInfo
    )
    {
        std::lock_guard<std::mutex> lock(sSlangMutex);
        ComPtr<IGlobalSession> globalSession = getGlobalSession();

        SessionDesc sessionDesc = {};
        sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_ROW_MAJOR;
        sessionDesc.fileSystem = nullptr;

        TargetDesc targetDesc = {};
        targetDesc.format = SLANG_SPIRV;
        targetDesc.profile = globalSession->findProfile(getSpirvProfile(target));
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;

        std::vector<PreprocessorMacroDesc> macroDescs;
        macroDescs.reserve(macros.size() + 1);
        macroDescs.emplace_back("RHI_BACKEND", "RHI_BACKEND_VULKAN");
        for (const auto& m : macros)
        {
            macroDescs.emplace_back(m.name.toCString(), m.value.toCString());
        }
        sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(macroDescs.size());
        sessionDesc.preprocessorMacros = macroDescs.data();

        std::string shaderDirStr = shaderDir.string();
        std::array<const char*, 1> searchPaths = { shaderDirStr.c_str() };
        sessionDesc.searchPathCount = static_cast<SlangInt>(searchPaths.size());
        sessionDesc.searchPaths = searchPaths.data();

        std::array<CompilerOptionEntry, 2> options;
        {
            CompilerOptionEntry& optimizationEntry = options[0];
            optimizationEntry.name = CompilerOptionName::Optimization;
            optimizationEntry.value.kind = CompilerOptionValueKind::Int;
            optimizationEntry.value.intValue0 = optimize ? SLANG_OPTIMIZATION_LEVEL_MAXIMAL : SLANG_OPTIMIZATION_LEVEL_NONE;

            CompilerOptionEntry& debugInfoEntry = options[1];
            debugInfoEntry.name = CompilerOptionName::DebugInformation;
            debugInfoEntry.value.kind = CompilerOptionValueKind::Int;
            debugInfoEntry.value.intValue0 = withDebugInfo ? SLANG_DEBUG_INFO_LEVEL_MAXIMAL : SLANG_DEBUG_INFO_LEVEL_NONE;
        }
        sessionDesc.compilerOptionEntries = options.data();
        sessionDesc.compilerOptionEntryCount = static_cast<uint32_t>(options.size());

        ComPtr<ISession> session;
        globalSession->createSession(sessionDesc, session.writeRef());

        ComPtr<IBlob> diagnosticBlob;
        ComPtr<IModule> module(session->loadModuleFromSourceString(
            name,
            fileName,
            source,
            diagnosticBlob.writeRef()
        ));

        if (!module)
        {
            if (diagnosticBlob && diagnosticBlob->getBufferSize() > 0)
            {
                LOG_ERROR("{}", (const char*)diagnosticBlob->getBufferPointer());
            }
            return {};
        }

        return compileDefinedEntryPoints(session, module, false);
    }

    std::vector<IShaderCompiler::CompiledStage> SlangShaderCompiler::compileToWgsls(
        const char* name,
        const char* source,
        const char* fileName,
        const std::filesystem::path& shaderDir,
        const rhi::ShaderCompileTarget& target,
        std::span<const ShaderMacro> macros,
        bool optimize,
        bool withDebugInfo
    )
    {
        assert(target.codeFormat == rhi::ShaderCodeFormat::Wgsl);

        std::lock_guard<std::mutex> lock(sSlangMutex);
        ComPtr<IGlobalSession> globalSession = getGlobalSession();

        SessionDesc sessionDesc = {};
        sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_ROW_MAJOR;
        sessionDesc.fileSystem = nullptr;

        TargetDesc targetDesc = {};
        targetDesc.format = SLANG_WGSL;
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;

        std::vector<PreprocessorMacroDesc> macroDescs;
        macroDescs.reserve(macros.size() + 1);
        macroDescs.emplace_back("RHI_BACKEND", "RHI_BACKEND_WEBGPU");
        for (const auto& m : macros)
        {
            macroDescs.emplace_back(m.name.toCString(), m.value.toCString());
        }
        sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(macroDescs.size());
        sessionDesc.preprocessorMacros = macroDescs.data();

        std::string shaderDirStr = shaderDir.string();
        std::array<const char*, 1> searchPaths = { shaderDirStr.c_str() };
        sessionDesc.searchPathCount = static_cast<SlangInt>(searchPaths.size());
        sessionDesc.searchPaths = searchPaths.data();

        std::array<CompilerOptionEntry, 2> options;
        {
            CompilerOptionEntry& optimizationEntry = options[0];
            optimizationEntry.name = CompilerOptionName::Optimization;
            optimizationEntry.value.kind = CompilerOptionValueKind::Int;
            optimizationEntry.value.intValue0 = optimize ? SLANG_OPTIMIZATION_LEVEL_MAXIMAL : SLANG_OPTIMIZATION_LEVEL_NONE;

            CompilerOptionEntry& debugInfoEntry = options[1];
            debugInfoEntry.name = CompilerOptionName::DebugInformation;
            debugInfoEntry.value.kind = CompilerOptionValueKind::Int;
            debugInfoEntry.value.intValue0 = withDebugInfo ? SLANG_DEBUG_INFO_LEVEL_MAXIMAL : SLANG_DEBUG_INFO_LEVEL_NONE;
        }
        sessionDesc.compilerOptionEntries = options.data();
        sessionDesc.compilerOptionEntryCount = static_cast<uint32_t>(options.size());

        ComPtr<ISession> session;
        globalSession->createSession(sessionDesc, session.writeRef());

        ComPtr<IBlob> diagnosticBlob;
        ComPtr<IModule> module(session->loadModuleFromSourceString(
            name,
            fileName,
            source,
            diagnosticBlob.writeRef()
        ));

        if (!module)
        {
            if (diagnosticBlob && diagnosticBlob->getBufferSize() > 0)
            {
                LOG_ERROR("{}", (const char*)diagnosticBlob->getBufferPointer());
            }
            return {};
        }

        std::vector<CompiledStage> result = compileDefinedEntryPoints(session, module, true);
        const std::string patchSource = collectSourceWithDependencies(module, source, fileName);
        for (CompiledStage& compiled : result)
        {
            const auto textEnd = std::find(compiled.code.begin(), compiled.code.end(), uint8_t(0));
            std::string wgslText = patchSubgroupUniformityForWgsl(patchPrimitiveIdForWgsl(
                patchStorageTextureFormatsForWgsl(patchSource.c_str(), patchPushConstantForWgsl(patchSource.c_str(), std::string(compiled.code.begin(), textEnd)))));
            compiled.code.assign(wgslText.begin(), wgslText.end());
            compiled.code.push_back(0);
        }
        return result;
    }

    std::optional<bool> SlangShaderCompiler::analyzeImplicitDerivatives(
        const char* name,
        const char* source,
        const char* fileName,
        const std::filesystem::path& shaderDir,
        std::span<const ShaderMacro> macros
    )
    {
        rhi::ShaderCompileTarget target;
        target.codeFormat = rhi::ShaderCodeFormat::Spirv;
        target.majorVersion = 1;
        target.minorVersion = 5;

        const std::vector<CompiledStage> stages = compileToSpirvs(name, source, fileName, shaderDir, target, macros, true, false);
        if (stages.empty())
            return std::nullopt;

        for (const CompiledStage& stage : stages)
        {
            if (spirvUsesImplicitDerivatives(stage.code))
                return true;
        }
        return false;
    }

    std::vector<std::string> SlangShaderCompiler::getDependencyFiles(
        const char* name,
        const char* source,
        const char* fileName,
        const std::filesystem::path& shaderDir,
        std::span<const ShaderMacro> macros,
        const rhi::ShaderCompileTarget& target
    )
    {
        std::vector<std::string> result;

        std::lock_guard<std::mutex> lock(sSlangMutex);
        ComPtr<IGlobalSession> globalSession = getGlobalSession();

        SessionDesc sessionDesc = {};
        sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_ROW_MAJOR;
        sessionDesc.fileSystem = nullptr;

        TargetDesc targetDesc = {};
        if (target.codeFormat == rhi::ShaderCodeFormat::Wgsl)
        {
            targetDesc.format = SLANG_WGSL;
        }
        else
        {
            targetDesc.format = SLANG_SPIRV;
            targetDesc.profile = globalSession->findProfile(getSpirvProfile(target));
        }
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;

        std::vector<PreprocessorMacroDesc> macroDescs;
        macroDescs.reserve(macros.size() + 1);
        macroDescs.emplace_back(
            "RHI_BACKEND",
            target.codeFormat == rhi::ShaderCodeFormat::Wgsl ? "RHI_BACKEND_WEBGPU" : "RHI_BACKEND_VULKAN"
        );
        for (const auto& m : macros)
        {
            macroDescs.emplace_back(m.name.toCString(), m.value.toCString());
        }
        sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(macroDescs.size());
        sessionDesc.preprocessorMacros = macroDescs.data();

        std::string shaderDirStr = shaderDir.string();
        std::array<const char*, 1> searchPaths = { shaderDirStr.c_str() };
        sessionDesc.searchPathCount = static_cast<SlangInt>(searchPaths.size());
        sessionDesc.searchPaths = searchPaths.data();

        ComPtr<ISession> session;
        globalSession->createSession(sessionDesc, session.writeRef());

        ComPtr<IBlob> diagnosticBlob;
        ComPtr<IModule> module(session->loadModuleFromSourceString(
            name,
            fileName,
            source,
            diagnosticBlob.writeRef()
        ));

        if (!module)
        {
            if (diagnosticBlob && diagnosticBlob->getBufferSize() > 0)
            {
                LOG_ERROR("{}", (const char*)diagnosticBlob->getBufferPointer());
            }
            return result;
        }

        SlangInt32 dependencyCount = module->getDependencyFileCount();
        result.reserve(static_cast<size_t>(dependencyCount));
        for (SlangInt32 i = 0; i < dependencyCount; ++i)
        {
            result.emplace_back(module->getDependencyFilePath(i));
        }

        return result;
    }
}
