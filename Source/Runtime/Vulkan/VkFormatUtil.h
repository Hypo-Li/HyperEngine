#pragma once
#include <Core/Common/Api.h>
#include <RHI/Texture.h>

#include "VolkInclude.h"

namespace hyp::vk
{
    HYP_API VkFormat convertToVkFormat(rhi::TextureFormat format);

    VkImageAspectFlags convertToVkImageAspectFlags(rhi::TextureAspect aspect);
}
