#pragma once
#include <Core/Common/Api.h>
#include <filesystem>

#include <Core/Common/HString.h>
#include <Core/Common/EnumBitwise.h>

#include <RenderBase/MaterialTypes.h>
#include <RenderBase/GpuResource/VertexLayout.h>

namespace hyp
{
    struct HYP_API BuiltinRenderTags
    {
        static const HString Opaque;
        static const HString Translucent;
        static const HString ShadowDepth;
        static const HString DepthOnly;
        static const HString CardCapture;
        static const HString SkyBackground;
        static const HString VolumetricCloud;
        static const HString Decal;
        static const HString VGResolve;
        static const HString VGResolveGrad;
        static const HString VGRasterMasked;
        static const HString VGRasterMaskedDepthOnly;
        static const HString VGRasterMaskedMesh;
        static const HString VGRasterMaskedMeshDepthOnly;
        static const HString HitTest;
    };

    // render tag 的可选特性标记,注册时声明,后续新特性直接在这里加新位,不再需要给
    // registerTag 加新的函数参数
    enum class RenderTagFlags : uint32_t
    {
        None = 0,
        // 该 render tag 的模板对 Opaque 材质完全不依赖材质参数/颜色(只依赖几何形变,即是否有
        // 顶点位置偏移)——约定:声明这个标记的模板的 FragmentMain 不能调用 evaluateMaterial()。
        // 静态、不透明、无顶点位置偏移的材质在这类 render tag 下会被 MaterialProxy 自动重定向到
        // 一份跨材质共享的规范化 shader/pipeline,省去逐材质切换 pipeline 的开销
        Geometry_Only = 1u << 0,
    };
    ENABLE_ENUM_CLASS_BITWISE(RenderTagFlags)

    // 纯配置数据(tag 名字/shader 模板/mask),不依赖 Device,逻辑线程和渲染线程都能安全访问,
    // 由 RenderBackend 持有,通过 Context::getRenderTagRegistry() 暴露给逻辑线程,不做成独立单例
    class HYP_API RenderTagRegistry
    {
    public:
        explicit RenderTagRegistry(const std::filesystem::path& shaderDir);

        uint32_t registerTag(
            HString renderTag,
            const std::string& shaderFileName,
            const std::string& shaderTemplate,
            RenderTagFlags flags = RenderTagFlags::None
        );

        bool hasFlags(HString renderTag, RenderTagFlags flags) const noexcept;

        uint32_t getRenderMask(HString renderTag);

        // Domain+BlendMode -> 这个材质要编译的内置 renderTag mask
        uint32_t getBuiltinRenderMask(MaterialDomain domain, BlendMode blendMode) const noexcept;

        std::string makeShaderSource(
            HString renderTag,
            const std::string& materialConstants,
            const std::string& materialResources,
            const std::string& materialImplementation,
            const std::string& vertexLayoutImplementation
        ) const;

        const std::string& getShaderFileName(HString renderTag) const;

        const std::string& getShaderTemplate(HString renderTag) const;

        uint32_t getRenderTagCount() const noexcept
        {
            return mRenderTagCount;
        }

        std::vector<HString> getRenderTags() const;

        uint32_t getBuiltinOpaqueMask() const noexcept
        {
            return mBuiltinOpaqueMask;
        }

        uint32_t getBuiltinTranslucentMask() const noexcept
        {
            return mBuiltinTranslucentMask;
        }

        uint32_t getBuiltinShadowDepthMask() const noexcept
        {
            return mBuiltinShadowDepthMask;
        }

        uint32_t getBuiltinDepthOnlyMask() const noexcept
        {
            return mBuiltinDepthOnlyMask;
        }

        uint32_t getBuiltinCardCaptureMask() const noexcept
        {
            return mBuiltinCardCaptureMask;
        }

        uint32_t getBuiltinSkyBackgroundMask() const noexcept
        {
            return mBuiltinSkyBackgroundMask;
        }

        uint32_t getBuiltinDecalMask() const noexcept
        {
            return mBuiltinDecalMask;
        }

        uint32_t getBuiltinVGResolveMask() const noexcept { return mBuiltinVGResolveMask; }
        uint32_t getBuiltinVGResolveGradMask() const noexcept { return mBuiltinVGResolveGradMask; }
        uint32_t getBuiltinVGRasterMaskedMask() const noexcept { return mBuiltinVGRasterMaskedMask; }
        uint32_t getBuiltinVGRasterMaskedDepthOnlyMask() const noexcept { return mBuiltinVGRasterMaskedDepthOnlyMask; }
        uint32_t getBuiltinVGRasterMaskedMeshMask() const noexcept { return mBuiltinVGRasterMaskedMeshMask; }
        uint32_t getBuiltinVGRasterMaskedMeshDepthOnlyMask() const noexcept { return mBuiltinVGRasterMaskedMeshDepthOnlyMask; }

        uint32_t getBuiltinHitTestMask() const noexcept
        {
            return mBuiltinHitTestMask;
        }

    private:
        uint32_t mRenderTagCount = 0;
        struct Entry
        {
            uint32_t renderMask;
            std::string shaderFileName;
            std::string shaderTemplate;
            RenderTagFlags flags;
        };
        std::unordered_map<HString, Entry> mRenderTagMap;

        uint32_t mBuiltinOpaqueMask;
        uint32_t mBuiltinTranslucentMask;
        uint32_t mBuiltinShadowDepthMask;
        uint32_t mBuiltinDepthOnlyMask;
        uint32_t mBuiltinCardCaptureMask;
        uint32_t mBuiltinSkyBackgroundMask;
        uint32_t mBuiltinVolumetricCloudMask;
        uint32_t mBuiltinDecalMask;
        uint32_t mBuiltinVGResolveMask;
        uint32_t mBuiltinVGResolveGradMask;
        uint32_t mBuiltinVGRasterMaskedMask;
        uint32_t mBuiltinVGRasterMaskedDepthOnlyMask;
        uint32_t mBuiltinVGRasterMaskedMeshMask;
        uint32_t mBuiltinVGRasterMaskedMeshDepthOnlyMask;
        uint32_t mBuiltinHitTestMask;
    };
}
