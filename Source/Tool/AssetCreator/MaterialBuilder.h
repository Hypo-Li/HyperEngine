#pragma once
#include "Spec.h"

#include <Engine/Material/MaterialInstance.h>
#include <Engine/Material/MaterialTemplate.h>
#include <Engine/Texture/Texture2D.h>

#include <string>

namespace hyp::tool
{
    // Checks the asset's root class without loading it.
    bool isTexture2DAsset(const std::string& assetPath);
    bool isTexture3DAsset(const std::string& assetPath);
    bool isMaterialTemplateAsset(const std::string& assetPath);
    bool isMaterialInstanceAsset(const std::string& assetPath);

    // Return nullptr when the asset is missing or its root object is of another class.
    Texture2D* loadTexture2D(const std::string& assetPath);
    MaterialTemplate* loadMaterialTemplate(const std::string& assetPath);
    MaterialInstance* loadMaterialInstance(const std::string& assetPath);

    MaterialParameterType toMaterialParameterType(ParameterKind kind);

    // Return nullptr and fill outError when a texture reference or parameter is rejected.
    MaterialTemplate* buildMaterialTemplate(const MaterialSpec& spec, std::string& outError);
    bool updateMaterialTemplate(MaterialTemplate& materialTemplate, const MaterialSpec& spec, std::string& outError);
    MaterialInstance* buildMaterialInstance(const InstanceSpec& spec, std::string& outError);
    bool updateMaterialInstance(MaterialInstance& instance, const InstanceSpec& spec, std::string& outError);
}
