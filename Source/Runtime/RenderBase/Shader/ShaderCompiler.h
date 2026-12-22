#pragma once
#include <filesystem>
#include <optional>
#include <vector>
#include <string>
#include <span>

#include <RenderBase/Shader/Shader.h>

namespace hyp
{
    // 材质 shader 编译能力的抽象接口——具体实现(基于 Slang)住在 Source/Editor/ShaderCompiler,
    // 编辑期专属工具库,RenderBase 作为更底层的库不能反过来依赖它, 只能通过 ModuleServiceRegistry
    // (见 Core/Common/ModuleServiceRegistry.h)按接口类型查找已注册的实现。运行期(未构建/未链接
    // Editor 工具链的配置)不存在任何实现, ModuleServiceRegistry::getService<IShaderCompiler>()
    // 返回 nullptr, ShaderCache 据此走只读查找烘焙数据的路径, 不再具备编译能力。
    class IShaderCompiler
    {
    public:
        enum class ShaderStage
        {
            Vertex,
            Fragment,
            Compute,
            Task,
            Mesh,
        };

        struct CompiledStage
        {
            ShaderStage stage;
            std::vector<uint8_t> code;
        };

        virtual ~IShaderCompiler() = default;

        // compileToSpirvs/compileToWgsls 编译模板里所有 [shader(...)] 标注的入口, 任何一个失败则整体返回空
        virtual std::vector<CompiledStage> compileToSpirvs(
            const char* name,
            const char* source,
            const char* fileName,
            const std::filesystem::path& shaderDir,
            const rhi::ShaderCompileTarget& target,
            std::span<const ShaderMacro> macros = {},
            bool optimize = true,
            bool withDebugInfo = false
        ) = 0;

        virtual std::vector<CompiledStage> compileToWgsls(
            const char* name,
            const char* source,
            const char* fileName,
            const std::filesystem::path& shaderDir,
            const rhi::ShaderCompileTarget& target,
            std::span<const ShaderMacro> macros = {},
            bool optimize = true,
            bool withDebugInfo = false
        ) = 0;

        // 编译 source 并检查优化后的产物是否仍含隐式导数或 quad 操作, 编译失败返回 nullopt
        virtual std::optional<bool> analyzeImplicitDerivatives(
            const char* name,
            const char* source,
            const char* fileName,
            const std::filesystem::path& shaderDir,
            std::span<const ShaderMacro> macros = {}
        ) = 0;

        // 返回这次解析实际展开到的所有文件路径(包括 #include/import 递归依赖),用于给缓存 key 提供依赖哈希
        virtual std::vector<std::string> getDependencyFiles(
            const char* name,
            const char* source,
            const char* fileName,
            const std::filesystem::path& shaderDir,
            std::span<const ShaderMacro> macros,
            const rhi::ShaderCompileTarget& target
        ) = 0;
    };
}
