#pragma once
#include <RHI/BindGroup.h>
#include <RHI/CommandList.h>
#include <RHI/Pipeline.h>
#include <RHI/Texture.h>

#include <memory>
#include <unordered_map>
#include <vector>

namespace hyp
{
    class PassShader;
    class RenderBackend;

    // 与单张纹理同寿命，由调用方在最后一次 GPU 使用结束后释放。
    struct TextureMipResources
    {
        std::vector<TRefCountPtr<rhi::TextureView>> views;
        std::vector<TRefCountPtr<rhi::BindGroup>> bindGroups;
    };

    class TextureMipGenerator
    {
    public:
        explicit TextureMipGenerator(RenderBackend& renderBackend);
        ~TextureMipGenerator();

        // 所有层的初始状态必须一致，Mip 0 已写入。调用时不能处于 Pass 内，调用后需重绑图形管线和 set 0。
        void generateMipChain(
            rhi::CommandList& cmdList,
            rhi::Texture& texture,
            TextureMipResources& resources,
            rhi::ResourceState oldState,
            rhi::ResourceState newState
        );

    private:
        rhi::Pipeline& getMipPipeline(rhi::TextureFormat format);
        void prepareMipResources(rhi::Texture& texture, TextureMipResources& resources);

        RenderBackend& mRenderBackend;
        std::unique_ptr<PassShader> mShader;
        TRefCountPtr<rhi::BindGroupLayout> mBindGroupLayout;
        TRefCountPtr<rhi::Sampler> mSampler;
        std::unordered_map<rhi::TextureFormat, TRefCountPtr<rhi::Pipeline>> mPipelines;
    };
}
