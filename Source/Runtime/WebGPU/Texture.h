#pragma once
#include <Core/Common/Api.h>
#include "Device.h"

#include <RHI/Texture.h>

namespace hyp::wgpu
{
    class Texture;

    class HYP_API TextureView : public rhi::TextureView
    {
    public:
        TextureView(Texture& texture, const rhi::TextureViewDesc& desc);

        ~TextureView() override;

        const Texture& getWgpuTexture() const noexcept;

        WGPUTextureView getHandle() const noexcept
        {
            return mTextureView;
        }

        void setDebugName(HString name) override;

    private:
        WGPUTextureView mTextureView = nullptr;
    };

    class HYP_API Texture : public rhi::Texture
    {
    public:
        Texture(const Device& device, const rhi::TextureDesc& desc, rhi::MemoryType memoryType);

        Texture(const Device& device, const rhi::TextureDesc& desc, rhi::MemoryType memoryType, WGPUTexture handle);

        ~Texture() override;

        Texture& operator=(WGPUTexture newHandle) noexcept
        {
            assert(!mOwnsHandle);
            mTexture = newHandle;
            return *this;
        }

        const Device& getWgpuDevice() const noexcept
        {
            return static_cast<const Device&>(getDevice());
        }

        WGPUTexture getHandle() const noexcept
        {
            return mTexture;
        }

        void setDebugName(HString name) override;

    protected:
        TRefCountPtr<rhi::TextureView> createViewImpl(const rhi::TextureViewDesc& desc) override;

    private:
        WGPUTexture mTexture = nullptr;
        bool mOwnsHandle = true;
    };
}
