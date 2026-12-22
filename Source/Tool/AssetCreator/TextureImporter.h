#pragma once
#include "Spec.h"

#include <Engine/Texture/Texture2D.h>
#include <Engine/Texture/Texture3D.h>

#include <string>

namespace hyp::tool
{
    // Returns nullptr and fills outError when the source cannot be decoded or the settings do not fit it.
    Texture2D* importTexture(const TextureSpec& spec, std::string& outError, Texture2D* existing = nullptr);
    Texture3D* importTexture3D(const TextureSpec& spec, std::string& outError);
}
