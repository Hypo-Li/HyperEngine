#include "MaterialBuilder.h"
#include "Job.h"
#include "SceneBuilder.h"

#include <Core/Asset/AssetManager.h>

#include <algorithm>
#include <string_view>
#include <vector>

namespace hyp::tool
{
    namespace
    {
        HString toHString(const std::string& text)
        {
            return text.empty() ? HString() : HString(std::string_view(text));
        }

        bool isAssetOfClass(const std::string& assetPath, Class* expected)
        {
            Asset* asset = getAssetManager().getAsset(assetPath);
            if (!asset)
                return false;
            Class* rootClass = asset->getRootClass();
            return rootClass && rootClass->isDerivedFrom(expected);
        }
    }

    bool isTexture2DAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, Texture2D::staticClass());
    }

    bool isTexture3DAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, Texture3D::staticClass());
    }

    bool isMaterialTemplateAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, MaterialTemplate::staticClass());
    }

    bool isMaterialInstanceAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, MaterialInstance::staticClass());
    }

    Texture2D* loadTexture2D(const std::string& assetPath)
    {
        if (!isTexture2DAsset(assetPath))
            return nullptr;
        return getAssetManager().getAsset(assetPath)->getOrLoadRootObject<Texture2D>();
    }

    MaterialTemplate* loadMaterialTemplate(const std::string& assetPath)
    {
        if (!isMaterialTemplateAsset(assetPath))
            return nullptr;
        return getAssetManager().getAsset(assetPath)->getOrLoadRootObject<MaterialTemplate>();
    }

    MaterialInstance* loadMaterialInstance(const std::string& assetPath)
    {
        if (!isMaterialInstanceAsset(assetPath))
            return nullptr;
        return getAssetManager().getAsset(assetPath)->getOrLoadRootObject<MaterialInstance>();
    }

    MaterialParameterType toMaterialParameterType(ParameterKind kind)
    {
        switch (kind)
        {
        case ParameterKind::Bool: return MaterialParameterType::Bool;
        case ParameterKind::Int: return MaterialParameterType::Int;
        case ParameterKind::Float: return MaterialParameterType::Float;
        case ParameterKind::Float2: return MaterialParameterType::Float2;
        case ParameterKind::Float3: return MaterialParameterType::Float3;
        case ParameterKind::Float4: return MaterialParameterType::Float4;
        case ParameterKind::Texture3D: return MaterialParameterType::Texture_3D;
        case ParameterKind::Font: return MaterialParameterType::Font;
        default: return MaterialParameterType::Texture_2D;
        }
    }

    namespace
    {
        bool resolveValue(const ParameterSpec& parameter, MaterialParameterValue& out, std::string& outError)
        {
            out = parameter.value;
            if (parameter.kind == ParameterKind::Texture3D)
            {
                if (!isTexture3DAsset(parameter.texture))
                {
                    outError = "parameter '" + parameter.name + "': '" + parameter.texture + "' is not a Texture3D asset";
                    return false;
                }
                Texture3D* texture = getAssetManager().getAsset(parameter.texture)->getOrLoadRootObject<Texture3D>();
                if (!texture) { outError = "cannot load Texture3D '" + parameter.texture + "'"; return false; }
                out = parameter.sampler ? MaterialParameterValue(texture, *parameter.sampler) : MaterialParameterValue(texture);
                return true;
            }
            if (parameter.kind == ParameterKind::Font)
            {
                Font* font = loadFont(parameter.font);
                if (!font)
                {
                    outError = "parameter '" + parameter.name + "': '" + parameter.font + "' is not a Font asset";
                    return false;
                }
                out = MaterialParameterValue(font);
                return true;
            }
            if (parameter.kind != ParameterKind::Texture2D)
                return true;

            Texture2D* texture = loadTexture2D(parameter.texture);
            if (!texture)
            {
                outError = "parameter '" + parameter.name + "': '" + parameter.texture + "' is not a Texture2D asset";
                return false;
            }
            out = parameter.sampler ? MaterialParameterValue(texture, *parameter.sampler)
                                    : MaterialParameterValue(texture);
            return true;
        }
    }

    MaterialTemplate* buildMaterialTemplate(const MaterialSpec& spec, std::string& outError)
    {
        MaterialTemplate* materialTemplate = createObject<MaterialTemplate>(nullptr);

        if (spec.domain)
            materialTemplate->setMaterialDomain(*spec.domain);
        if (spec.usage)
            materialTemplate->setMaterialUsage(*spec.usage);
        if (spec.blend)
            materialTemplate->setBlendMode(*spec.blend);
        if (spec.shading)
            materialTemplate->setShadingModel(*spec.shading);
        if (spec.alphaCutoff)
            materialTemplate->setAlphaCutoff(*spec.alphaCutoff);
        if (spec.ditherOpacityMask)
            materialTemplate->setDitherOpacityMask(*spec.ditherOpacityMask);
        if (spec.doubleSided)
            materialTemplate->setDoubleSided(*spec.doubleSided);
        if (spec.tangentSpaceNormal)
            materialTemplate->setTangentSpaceNormal(*spec.tangentSpaceNormal);
        if (spec.anisotropic)
            materialTemplate->setAnisotropic(*spec.anisotropic);
        materialTemplate->setMaterialSource(spec.source);
        if (spec.vertexPositionOffsetSource)
            materialTemplate->setVertexPositionOffsetSource(*spec.vertexPositionOffsetSource);

        for (const std::string& group : spec.groups)
        {
            if (!materialTemplate->addParameterGroup(toHString(group)))
            {
                outError = "addParameterGroup rejected '" + group + "'";
                return nullptr;
            }
        }

        for (const ParameterSpec& parameter : spec.parameters)
        {
            MaterialParameterValue value;
            if (!resolveValue(parameter, value, outError))
                return nullptr;
            if (!materialTemplate->addParameter(toHString(parameter.name), value, toHString(parameter.group)))
            {
                outError = "addParameter rejected '" + parameter.name + "'";
                return nullptr;
            }
        }

        for (const PrivateTextureSpec& privateTexture : spec.privateTextures)
        {
            if (isTexture3DAsset(privateTexture.texture))
            {
                Texture3D* texture = getAssetManager().getAsset(privateTexture.texture)->getOrLoadRootObject<Texture3D>();
                if (!texture || !materialTemplate->addPrivateTexture(toHString(privateTexture.name), texture, privateTexture.sampler))
                {
                    outError = "addPrivateTexture rejected '" + privateTexture.name + "'";
                    return nullptr;
                }
                continue;
            }
            Texture2D* texture = loadTexture2D(privateTexture.texture);
            if (!texture)
            {
                outError = "private texture '" + privateTexture.name + "': '" + privateTexture.texture + "' is not a Texture2D asset";
                return nullptr;
            }
            if (!materialTemplate->addPrivateTexture(toHString(privateTexture.name), texture, privateTexture.sampler))
            {
                outError = "addPrivateTexture rejected '" + privateTexture.name + "'";
                return nullptr;
            }
        }

        materialTemplate->apply();
        return materialTemplate;
    }

    bool updateMaterialTemplate(MaterialTemplate& materialTemplate, const MaterialSpec& spec, std::string& outError)
    {
        // Check types and resolve references before changing the loaded asset.
        std::vector<MaterialParameterValue> values;
        values.reserve(spec.parameters.size());
        for (const ParameterSpec& parameter : spec.parameters)
        {
            MaterialParameterValue value;
            if (!resolveValue(parameter, value, outError))
                return false;
            const uint32_t index = materialTemplate.getParameterIndex(toHString(parameter.name));
            if (index < materialTemplate.getParameterCount() &&
                materialTemplate.getParameters()[index].value.getType() != value.getType())
            {
                outError = "parameter '" + parameter.name + "' has a different type in the existing material";
                return false;
            }
            values.push_back(value);
        }
        std::vector<MaterialParameterValue> privateTextures;
        privateTextures.reserve(spec.privateTextures.size());
        for (const PrivateTextureSpec& privateTexture : spec.privateTextures)
        {
            if (isTexture3DAsset(privateTexture.texture))
            {
                Texture3D* texture = getAssetManager().getAsset(privateTexture.texture)->getOrLoadRootObject<Texture3D>();
                if (!texture) { outError = "private texture '" + privateTexture.name + "' cannot be loaded"; return false; }
                privateTextures.push_back(privateTexture.sampler ? MaterialParameterValue(texture, *privateTexture.sampler) : MaterialParameterValue(texture));
            }
            else
            {
                Texture2D* texture = loadTexture2D(privateTexture.texture);
                if (!texture) { outError = "private texture '" + privateTexture.name + "' cannot be loaded"; return false; }
                privateTextures.push_back(privateTexture.sampler ? MaterialParameterValue(texture, *privateTexture.sampler) : MaterialParameterValue(texture));
            }
        }

        if (spec.domain) materialTemplate.setMaterialDomain(*spec.domain);
        if (spec.usage) materialTemplate.setMaterialUsage(*spec.usage);
        if (spec.blend) materialTemplate.setBlendMode(*spec.blend);
        if (spec.shading) materialTemplate.setShadingModel(*spec.shading);
        if (spec.alphaCutoff) materialTemplate.setAlphaCutoff(*spec.alphaCutoff);
        if (spec.ditherOpacityMask) materialTemplate.setDitherOpacityMask(*spec.ditherOpacityMask);
        if (spec.doubleSided) materialTemplate.setDoubleSided(*spec.doubleSided);
        if (spec.tangentSpaceNormal) materialTemplate.setTangentSpaceNormal(*spec.tangentSpaceNormal);
        if (spec.anisotropic) materialTemplate.setAnisotropic(*spec.anisotropic);
        materialTemplate.setMaterialSource(spec.source);
        if (spec.vertexPositionOffsetSource)
            materialTemplate.setVertexPositionOffsetSource(*spec.vertexPositionOffsetSource);

        for (const std::string& group : spec.groups)
        {
            const HString name = toHString(group);
            if (std::find(materialTemplate.getParameterGroups().begin(), materialTemplate.getParameterGroups().end(), name) == materialTemplate.getParameterGroups().end())
                materialTemplate.addParameterGroup(name);
        }
        for (size_t i = 0; i < spec.parameters.size(); ++i)
        {
            const ParameterSpec& parameter = spec.parameters[i];
            const HString name = toHString(parameter.name);
            const uint32_t index = materialTemplate.getParameterIndex(name);
            if (index == materialTemplate.getParameterCount())
            {
                if (!materialTemplate.addParameter(name, values[i], toHString(parameter.group)))
                {
                    outError = "addParameter rejected '" + parameter.name + "'";
                    return false;
                }
            }
            else
            {
                materialTemplate.setParameterDefaultValue(index, values[i]);
                materialTemplate.setParameterGroup(name, toHString(parameter.group));
            }
        }
        for (size_t i = 0; i < spec.privateTextures.size(); ++i)
        {
            const PrivateTextureSpec& privateTexture = spec.privateTextures[i];
            const HString name = toHString(privateTexture.name);
            const uint32_t index = materialTemplate.getPrivateTextureIndex(name);
            if (index == materialTemplate.getPrivateTextures().size())
            {
                const auto& value = privateTextures[i];
                bool added = false;
                if (value.getType() == MaterialParameterType::Texture_3D)
                    added = materialTemplate.addPrivateTexture(name, value.get<SampledTexture3D>().texture, privateTexture.sampler);
                else
                    added = materialTemplate.addPrivateTexture(name, value.get<SampledTexture2D>().texture, privateTexture.sampler);
                if (!added)
                {
                    outError = "addPrivateTexture rejected '" + privateTexture.name + "'";
                    return false;
                }
            }
            else
            {
                if (!materialTemplate.setPrivateTextureValue(index, privateTextures[i]))
                {
                    outError = "setPrivateTextureValue rejected '" + privateTexture.name + "'";
                    return false;
                }
            }
        }
        materialTemplate.apply();
        return true;
    }

    MaterialInstance* buildMaterialInstance(const InstanceSpec& spec, std::string& outError)
    {
        MaterialTemplate* parent = loadMaterialTemplate(spec.parent);
        if (!parent)
        {
            outError = "parent '" + spec.parent + "' is not a MaterialTemplate asset";
            return nullptr;
        }

        MaterialInstance* instance = createObject<MaterialInstance>(nullptr);
        instance->setTemplate(parent);

        for (const ParameterSpec& parameter : spec.parameters)
        {
            const uint32_t index = parent->getParameterIndex(toHString(parameter.name));
            if (index >= parent->getParameterCount())
            {
                outError = "parent '" + spec.parent + "' has no parameter '" + parameter.name + "'";
                return nullptr;
            }

            MaterialParameterValue value;
            if (!resolveValue(parameter, value, outError))
                return nullptr;
            if (!instance->setParameterOverriddenValue(index, value))
            {
                outError = "override of '" + parameter.name + "' was rejected (type mismatch with the parent parameter)";
                return nullptr;
            }
        }

        if (spec.alphaCutoff)
            instance->setAlphaCutoffOverride(*spec.alphaCutoff);
        if (spec.doubleSided)
            instance->setDoubleSidedOverride(*spec.doubleSided);
        return instance;
    }

    bool updateMaterialInstance(MaterialInstance& instance, const InstanceSpec& spec, std::string& outError)
    {
        MaterialTemplate* parent = loadMaterialTemplate(spec.parent);
        if (!parent || instance.getTemplate() != parent)
        {
            outError = "existing instance does not have parent '" + spec.parent + "'";
            return false;
        }

        std::vector<std::pair<uint32_t, MaterialParameterValue>> values;
        values.reserve(spec.parameters.size());
        for (const ParameterSpec& parameter : spec.parameters)
        {
            const uint32_t index = parent->getParameterIndex(toHString(parameter.name));
            if (index >= parent->getParameterCount())
            {
                outError = "parent has no parameter '" + parameter.name + "'";
                return false;
            }
            MaterialParameterValue value;
            if (!resolveValue(parameter, value, outError))
                return false;
            if (parent->getParameters()[index].value.getType() != value.getType())
            {
                outError = "override of '" + parameter.name + "' has a different type from the parent";
                return false;
            }
            values.emplace_back(index, value);
        }

        for (uint32_t index = 0; index < parent->getParameterCount(); ++index)
            instance.setParameterOverrideEnabled(index, false);
        for (const auto& [index, value] : values)
        {
            if (!instance.setParameterOverriddenValue(index, value))
            {
                outError = "instance rejected a validated parameter override";
                return false;
            }
        }
        instance.setAlphaCutoffOverride(spec.alphaCutoff);
        instance.setDoubleSidedOverride(spec.doubleSided);
        return true;
    }
}
