#include <RenderBase/GpuResource/TextureMipGenerator.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/Shader/PassShaderUtils.h>

#include <GenerateTextureMip.generated.h>

#include <algorithm>
#include <cassert>
#include <cstdlib>

namespace hyp
{
    TextureMipGenerator::TextureMipGenerator(RenderBackend& renderBackend) :
        mRenderBackend(renderBackend)
    {
    }

    TextureMipGenerator::~TextureMipGenerator() = default;

    rhi::Pipeline& TextureMipGenerator::getMipPipeline(rhi::TextureFormat format)
    {
        auto it = mPipelines.find(format);
        if (it != mPipelines.end())
            return *it->second;

        if (!mShader)
        {
            mShader = std::make_unique<PassShader>(
                mRenderBackend.getDevice(), "GenerateTextureMip",
                makeVertexFragmentBytecode(mRenderBackend.getRHIBackend(),
                    GET_PASS_SHADER_BYTECODE(GenerateTextureMip, Vertex),
                    GET_PASS_SHADER_BYTECODE(GenerateTextureMip, Fragment)));
            mBindGroupLayout = createPassBindGroupLayout(mRenderBackend, generated::kGenerateTextureMip_Bindings);
            mSampler = mRenderBackend.getSamplerCache().getLinearClampNoMip();
        }

        auto& cache = mRenderBackend.getPipelineCache();
        PipelineCache::PipelineLayoutKey layoutKey{};
        layoutKey.bindGroupLayouts[0] = mBindGroupLayout.get();
        auto layout = cache.getOrCreateLayout(layoutKey);
        PipelineCache::GraphicsKey key{};
        key.pipelineLayout = layout.get();
        auto& state = key.pipelineState;
        state.shader = mShader->getVariant();
        state.topology = static_cast<uint32_t>(rhi::PrimitiveTopology::Triangle_List);
        state.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
        state.stencilState = StencilState::get();
        state.colorBlendState = ColorBlendState::get();
        using Format = rhi::TextureFormat;
        switch (format)
        {
        case Format::RGBA8_UNORM:
            state.attachmentFormats = AttachmentFormats::get<Format::Undefined, Format::RGBA8_UNORM>();
            break;
        case Format::RGBA8_SRGB:
            state.attachmentFormats = AttachmentFormats::get<Format::Undefined, Format::RGBA8_SRGB>();
            break;
        case Format::RGBA16_SFLOAT:
            state.attachmentFormats = AttachmentFormats::get<Format::Undefined, Format::RGBA16_SFLOAT>();
            break;
        default:
            assert(false && "Unsupported texture format for mip generation");
            std::abort();
        }

        return *mPipelines.emplace(format, cache.getOrCreateGraphicsPipeline(key)).first->second;
    }

    void TextureMipGenerator::prepareMipResources(rhi::Texture& texture, TextureMipResources& resources)
    {
        const auto& desc = texture.getDesc();
        if (!resources.views.empty())
        {
            assert(&resources.views.front()->getTexture() == &texture);
            assert(resources.views.size() == desc.mipCount && resources.bindGroups.size() == desc.mipCount - 1);
            return;
        }

        resources.views.reserve(desc.mipCount);
        resources.bindGroups.reserve(desc.mipCount - 1);
        // 采样视图不能覆盖同一绘制中作为颜色附件写入的层级。
        auto viewDesc = rhi::makeTextureDefaultViewDesc(desc);
        viewDesc.range.mipCount = 1;
        for (uint32_t mip = 0; mip < desc.mipCount; ++mip)
        {
            viewDesc.range.baseMip = mip;
            resources.views.push_back(texture.createView(viewDesc));
            if (mip + 1 == desc.mipCount)
                break;

            const rhi::TextureView* source = resources.views.back().get();
            const rhi::Sampler* sampler = mSampler.get();
            rhi::BindGroupEntry entries[2]{};
            entries[0].binding = 0;
            entries[0].type = rhi::BindingType::Sampled_Texture;
            entries[0].textures = { &source, 1 };
            entries[1].binding = 1;
            entries[1].type = rhi::BindingType::Sampler;
            entries[1].samplers = { &sampler, 1 };
            auto group = mRenderBackend.getDevice().createBindGroup(*mBindGroupLayout);
            group->update(entries);
            resources.bindGroups.push_back(std::move(group));
        }
    }

    void TextureMipGenerator::generateMipChain(
        rhi::CommandList& cmdList,
        rhi::Texture& texture,
        TextureMipResources& resources,
        rhi::ResourceState oldState,
        rhi::ResourceState newState)
    {
        using State = rhi::ResourceState;
        const auto& desc = texture.getDesc();
        assert(desc.type == rhi::TextureType::Texture_2D && desc.samples == 1 && desc.layerCount == 1);
        assert(desc.mipCount > 0 && oldState != State::None && newState != State::None);
        auto transition = [&](uint32_t baseMip, uint32_t count, State before, State after)
        {
            if (before == after)
                return;
            rhi::TextureBarrier barrier{ &texture, { rhi::TextureAspect::Color, baseMip, count, 0, 1 }, before, after };
            cmdList.insertBarriers({}, { &barrier, 1 });
        };
        if (desc.mipCount == 1)
        {
            transition(0, 1, oldState, newState);
            return;
        }

        assert(enumHasAllFlags(desc.usage, rhi::TextureUsage::Sampled | rhi::TextureUsage::Color_Attachment));
        auto& pipeline = getMipPipeline(desc.format);
        prepareMipResources(texture, resources);

        transition(0, 1, oldState, State::Shader_Sampled);
        transition(1, desc.mipCount - 1, oldState, State::Color_Attachment_Write);
        for (uint32_t mip = 1; mip < desc.mipCount; ++mip)
        {
            const uint32_t width = std::max(1u, desc.extent.x >> mip);
            const uint32_t height = std::max(1u, desc.extent.y >> mip);
            rhi::ColorAttachmentInfo target{};
            target.textureView = resources.views[mip].get();
            target.loadOp = rhi::AttachmentLoadOp::Dont_Care;
            target.storeOp = rhi::AttachmentStoreOp::Store;
            cmdList.beginRenderPass({ 0, 0, width, height }, rhi::DepthStencilAttachmentInfo{}, { &target, 1 });
            cmdList.bindPipeline(&pipeline);
            cmdList.setViewport(0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1);
            cmdList.setScissor(0, 0, width, height);
            cmdList.setBindGroup(0, rhi::PipelineBindPoint::Graphics, &pipeline.getLayout(), resources.bindGroups[mip - 1].get(), {});
            cmdList.draw(3, 1, 0, 0);
            cmdList.endRenderPass();
            transition(mip, 1, State::Color_Attachment_Write, State::Shader_Sampled);
        }
        transition(0, desc.mipCount, State::Shader_Sampled, newState);
    }
}
