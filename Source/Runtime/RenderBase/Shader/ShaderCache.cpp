#include <RenderBase/Shader/ShaderCache.h>
#include <RenderBase/Shader/RenderTagRegistry.h>
#include <RenderBase/Shader/ShaderCompiler.h>
#include <MaterialDependencyHashes.generated.h>

#include <Core/Common/Hash.h>
#include <Core/Common/LogSystem.h>
#include <Core/Common/ModuleServiceRegistry.h>
#include <Platform/Platform.h>

#include <cstring>
#include <stdexcept>
#include <unordered_map>

namespace hyp
{
    namespace
    {
        // 探测使用与材质用途匹配的布局, 因此顶点布局不能引入隐式导数或 quad 操作。
        const VertexAttributeMask kAnalysisVertexAttributeMask = VertexAttributeMask::Position
            | VertexAttributeMask::Normal
            | VertexAttributeMask::Tangent
            | VertexAttributeMask::Color
            | VertexAttributeMask::TexCoord0;

        constexpr uint32_t kDerivativeAnalysisVersion = 1;

        uint128_t hashStringContent(std::string_view str)
        {
            return Hash::compute(str, Hash::Algorithm128::xxHash);
        }

        uint128_t hashShaderMacros(std::span<const ShaderMacro> shaderMacros)
        {
            uint128_t seed{};
            for (const auto& macro : shaderMacros)
            {
                Hash::combine(seed, hashStringContent(macro.name.toStringView()));
                Hash::combine(seed, hashStringContent(macro.value.toStringView()));
            }
            return seed;
        }

    }

    ShaderCache::ShaderCache(
        RenderTagRegistry& renderTagRegistry,
        const std::filesystem::path& shaderDir,
        const rhi::ShaderCompileTarget& shaderCompileTarget
    ) :
        mRenderTagRegistry(renderTagRegistry),
        mShaderDir(shaderDir),
        mShaderCompileTarget(shaderCompileTarget),
        mCache(Platform::getExecutableDir() / "Caches", "Shaders", true),
        mAnalysisCache(Platform::getExecutableDir() / "Caches", "Materials")
    {
    }

    uint128_t ShaderCache::computeVariantKey(
        HString renderTag,
        VertexLayout vertexLayout,
        const std::string& materialConstants,
        const std::string& materialResources,
        const std::string& materialImplementation,
        std::span<const ShaderMacro> shaderMacros,
        bool withDebugInfo
    )
    {
        uint128_t key = computeContentKey(renderTag, vertexLayout, materialConstants, materialResources, materialImplementation, shaderMacros);
        Hash::combine(key, mShaderCompileTarget.codeFormat);
        Hash::combine(key, mShaderCompileTarget.majorVersion);
        Hash::combine(key, mShaderCompileTarget.minorVersion);
        Hash::combine(key, withDebugInfo);

        // 构建时由 Slang 解析依赖并生成哈希。编辑期/运行期使用同一个 key，
        // 查 DDC 前不再查询（或触发加载）编译器服务。
        Hash::combine(key, getDependencyHash(renderTag, vertexLayout));

        return key;
    }

    std::optional<bool> ShaderCache::analyzeImplicitDerivatives(
        const std::string& materialConstants,
        const std::string& materialResources,
        const std::string& materialImplementation,
        std::span<const ShaderMacro> shaderMacros
    )
    {
        const HString renderTag = BuiltinRenderTags::VGResolveGrad;
        const VertexLayout vertexLayout(VertexLayoutType::Static_Mesh, kAnalysisVertexAttributeMask);

        std::vector<ShaderMacro> analysisMacros(shaderMacros.begin(), shaderMacros.end());
        analysisMacros.emplace_back("RESOLVE_DERIVATIVE_ANALYSIS", "1");

        // 分析结果与设备无关, 所以不混入 mShaderCompileTarget
        uint128_t key = computeContentKey(renderTag, vertexLayout, materialConstants, materialResources, materialImplementation, analysisMacros);
        Hash::combine(key, getDependencyHash(renderTag, vertexLayout));
        Hash::combine(key, kDerivativeAnalysisVersion);

        if (std::optional<std::vector<uint8_t>> cached = mAnalysisCache.tryLoad(key); cached && cached->size() == 1)
            return (*cached)[0] != 0;

        IShaderCompiler* compiler = ModuleServiceRegistry::get().getService<IShaderCompiler>();
        if (!compiler)
            return std::nullopt;

        const std::string shaderSource = mRenderTagRegistry.makeShaderSource(
            renderTag, materialConstants, materialResources, materialImplementation, vertexLayout.getVertexAttributeImplementation());
        const std::string& shaderFileName = mRenderTagRegistry.getShaderFileName(renderTag);

        const std::optional<bool> usesDerivatives = compiler->analyzeImplicitDerivatives(
            "MaterialDerivativeAnalysis", shaderSource.c_str(), shaderFileName.c_str(), mShaderDir, analysisMacros);
        if (!usesDerivatives)
            return std::nullopt;

        const uint8_t result = *usesDerivatives ? 1 : 0;
        mAnalysisCache.save(key, std::span<const uint8_t>(&result, 1));
        return usesDerivatives;
    }

    uint128_t ShaderCache::computeContentKey(
        HString renderTag,
        VertexLayout vertexLayout,
        const std::string& materialConstants,
        const std::string& materialResources,
        const std::string& materialImplementation,
        std::span<const ShaderMacro> shaderMacros
    ) const
    {
        uint128_t renderTagHash = hashStringContent(mRenderTagRegistry.getShaderTemplate(renderTag));
        uint128_t materialConstantsHash = hashStringContent(materialConstants);
        uint128_t materialResourcesHash = hashStringContent(materialResources);
        uint128_t materialImplementationHash = hashStringContent(materialImplementation);
        uint128_t macrosHash = hashShaderMacros(shaderMacros);

        uint128_t key{};
        Hash::combine(key, renderTagHash);
        Hash::combine(key, vertexLayout.getType());
        Hash::combine(key, vertexLayout.getAttributeMask());
        Hash::combine(key, hashStringContent(vertexLayout.getVertexAttributeImplementation()));
        Hash::combine(key, materialConstantsHash);
        Hash::combine(key, materialResourcesHash);
        Hash::combine(key, materialImplementationHash);
        Hash::combine(key, macrosHash);
        return key;
    }

    uint128_t ShaderCache::getDependencyHash(HString renderTag, VertexLayout vertexLayout)
    {
        struct Key
        {
            HString renderTag;
            VertexLayoutType layoutType;

            bool operator==(const Key&) const noexcept = default;
        };
        struct KeyHash
        {
            size_t operator()(const Key& key) const noexcept
            {
                size_t seed = 0;
                Hash::combine(seed, key.renderTag);
                Hash::combine(seed, key.layoutType);
                return seed;
            }
        };
        static const auto dependencyHashes = []
        {
            std::unordered_map<Key, uint128_t, KeyHash> hashes;
            hashes.reserve(std::size(generated::kMaterialDependencyHashes));
            for (const auto& entry : generated::kMaterialDependencyHashes)
                hashes.emplace(Key{ HString(entry.renderTag), entry.layoutType }, entry.hash);
            return hashes;
        }();

        const auto it = dependencyHashes.find(Key{ renderTag, vertexLayout.getType() });
        if (it != dependencyHashes.end())
            return it->second;
        // 新增 tag/layout 时必须同步 CMake 中的有效组合表，不能用零哈希掩盖漏项。
        throw std::out_of_range("ShaderCache: renderTag/vertexLayout is missing from MaterialShaderDependencies.cmake");
    }

    std::optional<ShaderCache::CachedVariant> ShaderCache::tryLoad(uint128_t key) const
    {
        std::optional<std::vector<uint8_t>> blob = mCache.tryLoad(key);
        if (!blob)
            return std::nullopt;

        // 帧格式: [u32 size][bytes] 依次是 vertex、fragment、compute 三块, 缺的块当空 ——
        // DerivedDataCache 只管原始字节的存取, 这个变长 blob 的组帧/拆帧是 ShaderCache 自己的事
        size_t offset = 0;
        auto readChunk = [&](std::vector<uint8_t>& out) -> bool
        {
            if (offset + sizeof(uint32_t) > blob->size())
                return false;
            uint32_t size;
            std::memcpy(&size, blob->data() + offset, sizeof(size));
            offset += sizeof(size);
            if (offset + size > blob->size())
                return false;
            out.assign(blob->begin() + offset, blob->begin() + offset + size);
            offset += size;
            return true;
        };

        CachedVariant result;
        std::vector<uint8_t>* const chunks[] = { &result.vertexCode, &result.fragmentCode, &result.computeCode, &result.taskCode, &result.meshCode };
        for (std::vector<uint8_t>* chunk : chunks)
        {
            if (offset == blob->size())
                break;
            if (!readChunk(*chunk))
                return std::nullopt;
        }

        return result;
    }

    void ShaderCache::save(uint128_t key, const CachedVariant& variant) const
    {
        std::vector<uint8_t> blob;
        auto writeChunk = [&](std::span<const uint8_t> data)
        {
            uint32_t size = static_cast<uint32_t>(data.size());
            const uint8_t* sizeBytes = reinterpret_cast<const uint8_t*>(&size);
            blob.insert(blob.end(), sizeBytes, sizeBytes + sizeof(size));
            blob.insert(blob.end(), data.begin(), data.end());
        };
        writeChunk(variant.vertexCode);
        writeChunk(variant.fragmentCode);
        writeChunk(variant.computeCode);
        writeChunk(variant.taskCode);
        writeChunk(variant.meshCode);

        mCache.save(key, blob);
    }

    std::optional<ShaderCache::CachedVariant> ShaderCache::compileAndCache(
        uint128_t key,
        const char* name,
        const std::string& source,
        const char* fileName,
        std::span<const ShaderMacro> shaderMacros,
        bool withDebugInfo
    ) const
    {
        IShaderCompiler* compiler = ModuleServiceRegistry::get().getService<IShaderCompiler>();
        if (!compiler)
            return std::nullopt;

        // 光带调试符号不关优化, 调试器里局部变量会大量显示不可用
        const bool optimize = !withDebugInfo;

        std::vector<IShaderCompiler::CompiledStage> compiledStages;
        if (mShaderCompileTarget.codeFormat == rhi::ShaderCodeFormat::Spirv)
        {
            compiledStages = compiler->compileToSpirvs(name, source.c_str(), fileName, mShaderDir, mShaderCompileTarget, shaderMacros, optimize, withDebugInfo);
        }
        else if (mShaderCompileTarget.codeFormat == rhi::ShaderCodeFormat::Wgsl)
        {
            compiledStages = compiler->compileToWgsls(name, source.c_str(), fileName, mShaderDir, mShaderCompileTarget, shaderMacros, optimize, withDebugInfo);
        }

        if (compiledStages.empty())
            return std::nullopt;

        CachedVariant result;
        for (IShaderCompiler::CompiledStage& compiled : compiledStages)
        {
            switch (compiled.stage)
            {
            case IShaderCompiler::ShaderStage::Vertex: result.vertexCode = std::move(compiled.code); break;
            case IShaderCompiler::ShaderStage::Fragment: result.fragmentCode = std::move(compiled.code); break;
            case IShaderCompiler::ShaderStage::Compute: result.computeCode = std::move(compiled.code); break;
            case IShaderCompiler::ShaderStage::Task: result.taskCode = std::move(compiled.code); break;
            case IShaderCompiler::ShaderStage::Mesh: result.meshCode = std::move(compiled.code); break;
            }
        }

        const bool hasCompute = !result.computeCode.empty();
        const bool hasVertexFragment = !result.vertexCode.empty() && !result.fragmentCode.empty();
        const bool hasMeshFragment = !result.meshCode.empty() && !result.fragmentCode.empty();
        if (!hasCompute && !hasVertexFragment && !hasMeshFragment)
        {
            LOG_ERROR("ShaderCache: invalid entry point combination for {}; expected compute, vertex+fragment, or mesh+fragment", name);
            return std::nullopt;
        }

        save(key, result);
        return result;
    }
}
