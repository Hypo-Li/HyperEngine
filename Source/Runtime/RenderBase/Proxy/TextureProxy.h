#pragma once
#include <Core/Common/Api.h>
#include <RenderBase/Proxy/ResourceProxy.h>
#include <RenderBase/GpuResource/BindlessRegistry.h>
#include <RenderBase/GpuResource/StagingAllocator.h>

#include <RHI/Texture.h>
#include <RHI/CommandList.h>
#include <memory>

namespace hyp
{
    struct TextureMipResources;

    class HYP_API TextureProxy : public ResourceProxy
    {
    public:
        // 动态纹理用于实时图像，每次只提交紧密排列的完整 Mip 0，同帧上传并由 GPU 生成其余层级。
        TextureProxy(const rhi::TextureDesc& desc, bool dynamic = false);

        ~TextureProxy() noexcept;

        void stageUpload(std::vector<uint8_t>&& data, uint32_t mipLevel, uint32_t baseLayer = 0, uint32_t layerCount = 1);

        bool prepare(rhi::CommandList& cmdList) override;

        rhi::Texture& getTexture() const noexcept
        {
            return *mTexture;
        }

        rhi::TextureView& getTextureView() const noexcept
        {
            return *mTextureView;
        }

        BindlessHandle getBindlessHandle() const noexcept
        {
            return mBindlessHandle;
        }

    private:
        void flushUploads(rhi::CommandList& cmdList);

    private:
        TRefCountPtr<rhi::Texture> mTexture;
        TRefCountPtr<rhi::TextureView> mTextureView;
        BindlessHandle mBindlessHandle;

        struct PendingUpload
        {
            rhi::TextureSlice slice;
            std::vector<uint8_t> data;
            uint32_t nextUnit = 0;
            uint32_t nextRow = 0;
        };
        std::vector<PendingUpload> mPendingUploads;

        bool mInitialized = false;
        bool mDynamic = false;
        std::unique_ptr<TextureMipResources> mMipResources;
    };

    template <>
    struct TProxyTraits<ProxyType::Texture>
    {
        using Proxy = TextureProxy;
    };
}
