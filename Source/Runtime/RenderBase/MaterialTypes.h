#pragma once
#include <Core/Common/Api.h>
#include <cstdint>
#include <Core/Common/EnumBitwise.h>
#include <Core/Reflection/Reflection.h>

namespace hyp
{
    enum class MaterialDomain : uint8_t
    {
        Surface,
        Decal,
        Volume,
        Post_Process,
        User_Interface,
        Sky,

        Count,
    };

    template <> HYP_API Type* Reflection::createType<MaterialDomain>();

    enum class MaterialUsage : uint8_t
    {
        Default,
        Spline_Mesh,
        Globe,
        Volumetric_Cloud,
        Count,
    };

    template <> HYP_API Type* Reflection::createType<MaterialUsage>();

    HYP_API bool isMaterialUsageSupported(MaterialDomain domain, MaterialUsage usage) noexcept;

    enum class BlendMode : uint8_t
    {
        Opaque,
        Masked,
        Translucent,
        Additive,
        Multiply,

        Count,
    };

    template <> HYP_API Type* Reflection::createType<BlendMode>();

    enum class ShadingModel : uint8_t
    {
        Unlit,
        Standard,
        Clear_Coat,
        Sheen,
        From_Material, // 每像素运行期决定, 代价是各 shading model 专属字段没法被编译器死代码消除

        Count,
    };

    template <> HYP_API Type* Reflection::createType<ShadingModel>();

    enum class DecalWriteFlags : uint8_t
    {
        None = 0,
        Base_Color = 1u << 0,
        Normal = 1u << 1,
        Metallic_Roughness_Specular = 1u << 2,
        Emissive = 1u << 3,
    };
    ENABLE_ENUM_CLASS_BITWISE(DecalWriteFlags)

    template <> HYP_API Type* Reflection::createType<DecalWriteFlags>();

    enum class DerivativeMode : uint8_t
    {
        Automatic,
        Analytic,
        Implicit,

        Count,
    };

    template <> HYP_API Type* Reflection::createType<DerivativeMode>();

    const char* getShaderMacroName(MaterialDomain domain) noexcept;

    const char* getShaderMacroName(MaterialUsage usage) noexcept;

    const char* getShaderMacroName(BlendMode blendMode) noexcept;

    const char* getShaderMacroName(ShadingModel shadingModel) noexcept;

    enum class MaterialParameterType : uint8_t
    {
        Bool,
        Int,
        Float,
        Float2,
        Float3,
        Float4,
        Texture_2D,
        Texture_2D_Array,
        Texture_3D,
        Texture_Cube,
        Font,

        Count,
    };

    template <> HYP_API Type* Reflection::createType<MaterialParameterType>();

    inline bool isTextureParameterType(MaterialParameterType type) noexcept
    {
        if (type == MaterialParameterType::Texture_2D ||
            type == MaterialParameterType::Texture_2D_Array ||
            type == MaterialParameterType::Texture_3D ||
            type == MaterialParameterType::Texture_Cube)
            return true;
        return false;
    }
}
