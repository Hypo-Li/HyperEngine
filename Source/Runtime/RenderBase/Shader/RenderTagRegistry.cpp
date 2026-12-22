#include <RenderBase/Shader/RenderTagRegistry.h>

#include <filesystem>
#include <fstream>

namespace hyp
{
    const HString BuiltinRenderTags::Opaque = "Builtin_Opaque";
    const HString BuiltinRenderTags::Translucent = "Builtin_Translucent";
    const HString BuiltinRenderTags::ShadowDepth = "Builtin_ShadowDepth";
    const HString BuiltinRenderTags::DepthOnly = "Builtin_DepthOnly";
    const HString BuiltinRenderTags::CardCapture = "Builtin_CardCapture";
    const HString BuiltinRenderTags::SkyBackground = "Builtin_SkyBackground";
    const HString BuiltinRenderTags::VolumetricCloud = "Builtin_VolumetricCloud";
    const HString BuiltinRenderTags::Decal = "Builtin_Decal";
    const HString BuiltinRenderTags::VGResolve = "Builtin_VGResolve";
    const HString BuiltinRenderTags::VGResolveGrad = "Builtin_VGResolveGrad";
    const HString BuiltinRenderTags::VGRasterMasked = "Builtin_VGRasterMasked";
    const HString BuiltinRenderTags::VGRasterMaskedDepthOnly = "Builtin_VGRasterMaskedDepthOnly";
    const HString BuiltinRenderTags::VGRasterMaskedMesh = "Builtin_VGRasterMaskedMesh";
    const HString BuiltinRenderTags::VGRasterMaskedMeshDepthOnly = "Builtin_VGRasterMaskedMeshDepthOnly";
    const HString BuiltinRenderTags::HitTest = "Builtin_HitTest";

    std::string readShaderTemplate(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        file.seekg(0, std::ios::end);
        size_t size = static_cast<size_t>(file.tellg());
        file.seekg(0, std::ios::beg);

        std::string shaderTemplate(size, '\0');
        file.read(shaderTemplate.data(), size);
        return shaderTemplate;
    }

    RenderTagRegistry::RenderTagRegistry(const std::filesystem::path& shaderDir)
    {
        std::string opaquePath = (shaderDir / "Material/Opaque.slang").string();
        std::string translucentPath = (shaderDir / "Material/Translucent.slang").string();
        std::string shadowDepthPath = (shaderDir / "Material/ShadowDepth.slang").string();
        std::string cardCapturePath = (shaderDir / "Material/CardCapture.slang").string();
        std::string skyBackgroundPath = (shaderDir / "Material/SkyBackground.slang").string();
        std::string volumetricCloudPath = (shaderDir / "Material/VolumetricCloud.slang").string();
        std::string decalPath = (shaderDir / "Material/Decal.slang").string();
        std::string vgResolvePath = (shaderDir / "Material/VGResolve.slang").string();
        std::string vgResolveGradPath = (shaderDir / "Material/VGResolveGrad.slang").string();
        std::string vgRasterMaskedPath = (shaderDir / "Material/VGRasterMasked.slang").string();
        std::string vgRasterMaskedDepthOnlyPath = (shaderDir / "Material/VGRasterMaskedDepthOnly.slang").string();
        std::string vgRasterMaskedMeshPath = (shaderDir / "Material/VGRasterMaskedMesh.slang").string();
        std::string vgRasterMaskedMeshDepthOnlyPath = (shaderDir / "Material/VGRasterMaskedMeshDepthOnly.slang").string();
        std::string hitTestPath = (shaderDir / "Material/HitTest.slang").string();

        mBuiltinOpaqueMask = registerTag(BuiltinRenderTags::Opaque, opaquePath, readShaderTemplate(opaquePath));
        mBuiltinTranslucentMask = registerTag(BuiltinRenderTags::Translucent, translucentPath, readShaderTemplate(translucentPath));
        mBuiltinShadowDepthMask = registerTag(BuiltinRenderTags::ShadowDepth, shadowDepthPath, readShaderTemplate(shadowDepthPath), RenderTagFlags::Geometry_Only);
        mBuiltinDepthOnlyMask = registerTag(BuiltinRenderTags::DepthOnly, shadowDepthPath, readShaderTemplate(shadowDepthPath), RenderTagFlags::Geometry_Only);
        mBuiltinCardCaptureMask = registerTag(BuiltinRenderTags::CardCapture, cardCapturePath, readShaderTemplate(cardCapturePath));
        mBuiltinSkyBackgroundMask = registerTag(BuiltinRenderTags::SkyBackground, skyBackgroundPath, readShaderTemplate(skyBackgroundPath));
        mBuiltinVolumetricCloudMask = registerTag(BuiltinRenderTags::VolumetricCloud, volumetricCloudPath, readShaderTemplate(volumetricCloudPath));
        mBuiltinDecalMask = registerTag(BuiltinRenderTags::Decal, decalPath, readShaderTemplate(decalPath));
        mBuiltinVGResolveMask = registerTag(BuiltinRenderTags::VGResolve, vgResolvePath, readShaderTemplate(vgResolvePath));
        mBuiltinVGResolveGradMask = registerTag(BuiltinRenderTags::VGResolveGrad, vgResolveGradPath, readShaderTemplate(vgResolveGradPath));
        mBuiltinVGRasterMaskedMask = registerTag(BuiltinRenderTags::VGRasterMasked, vgRasterMaskedPath, readShaderTemplate(vgRasterMaskedPath));
        mBuiltinVGRasterMaskedDepthOnlyMask = registerTag(BuiltinRenderTags::VGRasterMaskedDepthOnly, vgRasterMaskedDepthOnlyPath, readShaderTemplate(vgRasterMaskedDepthOnlyPath));
        mBuiltinVGRasterMaskedMeshMask = registerTag(BuiltinRenderTags::VGRasterMaskedMesh, vgRasterMaskedMeshPath, readShaderTemplate(vgRasterMaskedMeshPath));
        mBuiltinVGRasterMaskedMeshDepthOnlyMask = registerTag(BuiltinRenderTags::VGRasterMaskedMeshDepthOnly, vgRasterMaskedMeshDepthOnlyPath, readShaderTemplate(vgRasterMaskedMeshDepthOnlyPath));
        mBuiltinHitTestMask = registerTag(BuiltinRenderTags::HitTest, hitTestPath, readShaderTemplate(hitTestPath), RenderTagFlags::Geometry_Only);
    }

    uint32_t RenderTagRegistry::registerTag(
        HString renderTag,
        const std::string& shaderFileName,
        const std::string& shaderTemplate,
        RenderTagFlags flags
    )
    {
        auto it = mRenderTagMap.find(renderTag);
        if (it == mRenderTagMap.end())
        {
            auto& entry = mRenderTagMap[renderTag];
            entry.renderMask = 1u << mRenderTagCount;
            entry.shaderFileName = shaderFileName;
            entry.shaderTemplate = shaderTemplate;
            entry.flags = flags;
            mRenderTagCount++;
            return entry.renderMask;
        }
        return it->second.renderMask;
    }

    std::vector<HString> RenderTagRegistry::getRenderTags() const
    {
        std::vector<HString> renderTags;
        renderTags.reserve(mRenderTagMap.size());
        for (const auto& [renderTag, entry] : mRenderTagMap)
            renderTags.push_back(renderTag);
        return renderTags;
    }

    bool RenderTagRegistry::hasFlags(HString renderTag, RenderTagFlags flags) const noexcept
    {
        auto it = mRenderTagMap.find(renderTag);
        if (it == mRenderTagMap.end())
            return false;
        return enumHasAllFlags(it->second.flags, flags);
    }

    uint32_t RenderTagRegistry::getRenderMask(HString renderTag)
    {
        auto it = mRenderTagMap.find(renderTag);
        if (it != mRenderTagMap.end())
        {
            return it->second.renderMask;
        }
        return 0u;
    }

    const std::string& RenderTagRegistry::getShaderFileName(HString renderTag) const
    {
        return mRenderTagMap.at(renderTag).shaderFileName;
    }

    const std::string& RenderTagRegistry::getShaderTemplate(HString renderTag) const
    {
        return mRenderTagMap.at(renderTag).shaderTemplate;
    }

    uint32_t RenderTagRegistry::getBuiltinRenderMask(MaterialDomain domain, BlendMode blendMode) const noexcept
    {
        uint32_t renderMask = 0u;
        switch (domain)
        {
        case MaterialDomain::Surface:
        {
            if (blendMode == BlendMode::Opaque || blendMode == BlendMode::Masked)
            {
                renderMask |= mBuiltinOpaqueMask;
                renderMask |= mBuiltinDepthOnlyMask;
                renderMask |= mBuiltinShadowDepthMask;
                renderMask |= mBuiltinCardCaptureMask;
                renderMask |= mBuiltinVGResolveMask | mBuiltinVGResolveGradMask;
                if (blendMode == BlendMode::Masked)
                {
                    renderMask |= mBuiltinVGRasterMaskedMask
                        | mBuiltinVGRasterMaskedDepthOnlyMask
                        | mBuiltinVGRasterMaskedMeshMask
                        | mBuiltinVGRasterMaskedMeshDepthOnlyMask;
                }
            }
            else
            {
                renderMask |= mBuiltinTranslucentMask;
            }
            break;
        }
        case MaterialDomain::Sky:
        {
            renderMask |= mBuiltinSkyBackgroundMask;
            break;
        }
        case MaterialDomain::Volume:
        {
            renderMask |= mBuiltinVolumetricCloudMask;
            break;
        }
        case MaterialDomain::Decal:
        {
            renderMask |= mBuiltinDecalMask;
            break;
        }
        default:
            break;
        }
        return renderMask;
    }

    std::string RenderTagRegistry::makeShaderSource(
        HString renderTag,
        const std::string& materialConstants,
        const std::string& materialResources,
        const std::string& materialImplementation,
        const std::string& vertexLayoutImplementation
    ) const
    {
        std::string shaderSource = getShaderTemplate(renderTag);

        const auto replaceTag = [&shaderSource](std::string_view tag, const std::string& text)
        {
            auto pos = shaderSource.find(tag);
            if (pos != std::string::npos)
            {
                shaderSource.replace(pos, tag.length(), text);
            }
        };
        replaceTag("[MATERIAL_CONSTANTS]", materialConstants);
        replaceTag("[MATERIAL_RESOURCES]", materialResources);
        replaceTag("[MATERIAL_IMPLEMENTATION]", materialImplementation);

        replaceTag("[VERTEX_LAYOUT_IMPLEMENTATION]", vertexLayoutImplementation);

        return shaderSource;
    }

}
