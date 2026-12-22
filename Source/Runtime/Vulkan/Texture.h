#pragma once
#include <Core/Common/Api.h>
#include "Device.h"

#include <RHI/Texture.h>

namespace hyp::vk
{
    class Texture;
    class HYP_API TextureView : public rhi::TextureView
    {
    public:
        TextureView(Texture& texture, const rhi::TextureViewDesc& desc);

        ~TextureView();

        const Texture& getVkTexture() const noexcept;

        VkImageView getHandle() const noexcept
        {
            return mImageView;
        }

        void setDebugName(HString name) override;

    private:
        VkImageView mImageView = VK_NULL_HANDLE;
    };

    class HYP_API Texture : public rhi::Texture
    {
    public:
        Texture(const Device& device, const rhi::TextureDesc& desc, rhi::MemoryType memoryType);

        Texture(const Device& device, const rhi::TextureDesc& desc, rhi::MemoryType memoryType, VkImage image);

        ~Texture();

        const Device& getVkDevice() const noexcept
        {
            return static_cast<const Device&>(getDevice());
        }

        VkImage getHandle() const noexcept
        {
            return mImage;
        }

        void setDebugName(HString name) override;

    protected:
        TRefCountPtr<rhi::TextureView> createViewImpl(const rhi::TextureViewDesc& desc) override;

    private:
        VkImage mImage = VK_NULL_HANDLE;
        VmaAllocation mAllocation = VK_NULL_HANDLE;
    };
}
