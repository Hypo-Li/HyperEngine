#pragma once
#include <RenderBase/GpuResource/VertexLayout.h>

#include <Core/Common/DerivedDataCache.h>
#include <Core/Common/HString.h>
#include <RHI/ShaderModule.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hyp
{
    class RenderTagRegistry;
    struct ShaderMacro;

    // 材质 shader 字节码的本地内容寻址缓存,纯粹是编译结果的派生数据(不进材质资产),
    // 命中与否只影响是否要重新调用 Slang,算错了最多多编译一次,不会导致正确性问题
    class ShaderCache
    {
    public:
        struct CachedVariant
        {
            std::vector<uint8_t> vertexCode;
            std::vector<uint8_t> fragmentCode;
            std::vector<uint8_t> computeCode;
            std::vector<uint8_t> taskCode;
            std::vector<uint8_t> meshCode;
        };

        ShaderCache(
            RenderTagRegistry& renderTagRegistry,
            const std::filesystem::path& shaderDir,
            const rhi::ShaderCompileTarget& shaderCompileTarget
        );

        // 依赖哈希由 CMake 按 (renderTag, 顶点布局类型) 生成，同一组合的所有材质共用。
        // withDebugInfo 会影响 Slang 实际吐出的字节码(带不带调试符号),必须算进 key 里——不然 Debug/
        // Release 两个配置共用同一个缓存目录时,先编译过的那个配置的产物会被另一个配置误命中
        // 缓存复用,Release 可能因此意外带着调试信息,或者 Debug 用到不带调试信息、没法在 RenderDoc/PIX
        // 里对应回源码的版本
        uint128_t computeVariantKey(
            HString renderTag,
            VertexLayout vertexLayout,
            const std::string& materialConstants,
            const std::string& materialResources,
            const std::string& materialImplementation,
            std::span<const ShaderMacro> shaderMacros,
            bool withDebugInfo
        );

        std::optional<CachedVariant> tryLoad(uint128_t key) const;

        void save(uint128_t key, const CachedVariant& variant) const;

        // 编译 (name, source) 的 shader 字节码, 成功后顺带调用 save() 落盘缓存。
        // IShaderCompiler 未注册时直接返回 nullopt, 不做任何事——调用方不需要自己先判断
        // hasCompiler() 再决定要不要走这条路径, 但如果已经确定要回退 ErrorMaterialShader
        // 就没必要再调用这个方法, hasCompiler() 可以用来提前短路
        std::optional<CachedVariant> compileAndCache(
            uint128_t key,
            const char* name,
            const std::string& source,
            const char* fileName,
            std::span<const ShaderMacro> shaderMacros,
            bool withDebugInfo
        ) const;

        // 缓存未命中且 IShaderCompiler 不可用或编译失败时返回 nullopt, 此时不写缓存
        std::optional<bool> analyzeImplicitDerivatives(
            const std::string& materialConstants,
            const std::string& materialResources,
            const std::string& materialImplementation,
            std::span<const ShaderMacro> shaderMacros
        );

    private:
        // ContentKey:renderTag 模板文本哈希 + vertexLayout + 材质实现文本哈希 + 宏哈希，
        // 纯字符串/字节哈希；调用方再混入各自需要的 target/依赖哈希组成完整 key。
        uint128_t computeContentKey(
            HString renderTag,
            VertexLayout vertexLayout,
            const std::string& materialConstants,
            const std::string& materialResources,
            const std::string& materialImplementation,
            std::span<const ShaderMacro> shaderMacros
        ) const;

        uint128_t getDependencyHash(HString renderTag, VertexLayout vertexLayout);

    private:
        RenderTagRegistry& mRenderTagRegistry;
        std::filesystem::path mShaderDir;
        rhi::ShaderCompileTarget mShaderCompileTarget;
        DerivedDataCache mCache;
        DerivedDataCache mAnalysisCache;
    };
}
