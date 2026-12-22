#pragma once
#include <Core/Common/Api.h>
#include <RHI/Texture.h>

#include <cstdint>
#include <dawn/webgpu.h>

namespace hyp::wgpu
{
    HYP_API WGPUTextureFormat convertTextureFormat(rhi::TextureFormat format) noexcept;

    WGPUTextureViewDimension convertTextureViewType(rhi::TextureViewType type) noexcept;
}
