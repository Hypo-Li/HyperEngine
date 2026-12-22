#include <Renderer/RenderPass/RenderPassUtils.h>

#include <algorithm>

namespace hyp
{
    GraphicsPipelineState createFullscreenPipelineState()
    {
        GraphicsPipelineState state;
        state.topology = static_cast<uint32_t>(rhi::PrimitiveTopology::Triangle_List);
        state.samples = 0;
        state.cullMode = static_cast<uint32_t>(rhi::CullMode::Back);
        state.frontFace = static_cast<uint32_t>(rhi::FrontFace::Counter_Clockwise);
        state.depthTestEnable = 0;
        state.depthWriteEnable = 0;
        state.depthCompareOp = static_cast<uint32_t>(rhi::CompareOp::Greater_Equal);
        state.stencilTestEnable = 0;
        state.stencilState = StencilState::get();
        state.colorBlendState = ColorBlendState::get();
        return state;
    }

    GraphicsPipelineState createBillboardPipelineState()
    {
        GraphicsPipelineState state;
        state.topology = static_cast<uint32_t>(rhi::PrimitiveTopology::Triangle_Strip);
        state.samples = 0;
        state.cullMode = static_cast<uint32_t>(rhi::CullMode::Back);
        state.frontFace = static_cast<uint32_t>(rhi::FrontFace::Counter_Clockwise);
        state.depthTestEnable = 1;
        state.depthWriteEnable = 0;
        state.depthCompareOp = static_cast<uint32_t>(rhi::CompareOp::Greater_Equal);
        state.stencilTestEnable = 0;
        state.stencilState = StencilState::get();
        state.colorBlendState = ColorBlendState::get();
        return state;
    }

    GraphicsPipelineState createOpaqueMeshPipelineState(bool doubleSided, rhi::CompareOp depthCompareOp)
    {
        GraphicsPipelineState state;
        state.topology = static_cast<uint32_t>(rhi::PrimitiveTopology::Triangle_List);
        state.samples = 0;
        state.cullMode = static_cast<uint32_t>(doubleSided ? rhi::CullMode::None : rhi::CullMode::Back);
        state.frontFace = static_cast<uint32_t>(rhi::FrontFace::Counter_Clockwise);
        state.depthTestEnable = 1;
        state.depthWriteEnable = 1;
        state.depthCompareOp = static_cast<uint32_t>(depthCompareOp);
        state.stencilTestEnable = 0;
        state.stencilState = StencilState::get();
        state.colorBlendState = ColorBlendState::get();
        return state;
    }

    rhi::PipelineLayout* createRenderPassPipelineLayout(
        RendererContext& rendererContext,
        const rhi::BindGroupLayout* passOrMaterialLayout,
        const rhi::BindGroupLayout* instanceLayout)
    {
        auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();
        PipelineCache::PipelineLayoutKey key;
        key.bindGroupLayouts[0] = &rendererContext.getGlobalDataBindGroupLayout();
        key.bindGroupLayouts[1] = &rendererContext.getViewDataManager().getBindGroupLayout();
        key.bindGroupLayouts[2] = passOrMaterialLayout;
        key.bindGroupLayouts[3] = instanceLayout;
        return pipelineCache.getOrCreateLayout(key);
    }

    rhi::Pipeline* createComputePipeline(
        RendererContext& rendererContext,
        ShaderVariant shaderVariant,
        const rhi::BindGroupLayout& passLayout,
        const rhi::BindGroupLayout* instanceLayout)
    {
        auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, &passLayout, instanceLayout);
        auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();
        PipelineCache::ComputeKey key;
        key.shader = shaderVariant;
        key.pipelineLayout = pipelineLayout;
        return pipelineCache.getOrCreateComputePipeline(key);
    }

    rhi::PipelineLayout* createStandalonePipelineLayout(
        RendererContext& rendererContext,
        const rhi::BindGroupLayout& passLayout)
    {
        auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();
        PipelineCache::PipelineLayoutKey layoutKey{};
        layoutKey.bindGroupLayouts[0] = &passLayout;
        return pipelineCache.getOrCreateLayout(layoutKey);
    }

    rhi::Pipeline* createStandaloneComputePipeline(
        RendererContext& rendererContext,
        ShaderVariant shaderVariant,
        const rhi::BindGroupLayout& passLayout)
    {
        auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();
        PipelineCache::ComputeKey key;
        key.shader = shaderVariant;
        key.pipelineLayout = createStandalonePipelineLayout(rendererContext, passLayout);
        return pipelineCache.getOrCreateComputePipeline(key);
    }

    rhi::Pipeline* createStandaloneGraphicsPipeline(
        RendererContext& rendererContext,
        GraphicsPipelineState pipelineState,
        const rhi::BindGroupLayout& passLayout)
    {
        auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();
        PipelineCache::GraphicsKey key;
        key.pipelineState = std::move(pipelineState);
        key.pipelineLayout = createStandalonePipelineLayout(rendererContext, passLayout);
        return pipelineCache.getOrCreateGraphicsPipeline(key);
    }

    ScopedGlobalBindGroupRestore::~ScopedGlobalBindGroupRestore()
    {
        auto& cmdList = mContext.getCommandList();
        auto& globalBindings = mContext.getRenderBackend().getGlobalBindings();
        cmdList.setBindGroup(0, mBindPoint, &globalBindings.getPipelineLayout(),
            &globalBindings.getGlobalDataBindGroup(), {});
        if (mViewId)
        {
            auto& views = mRendererContext.getViewDataManager();
            uint32_t offset = views.getViewDataDynamicOffset(*mViewId);
            cmdList.setBindGroup(1, mBindPoint, &mRendererContext.getGlobalPipelineLayout(),
                &views.getBindGroup(), { &offset, 1 });
        }
    }

    void setViewportAndScissor(rhi::CommandList& cmdList, float4 inViewport)
    {
        cmdList.setViewport(
            inViewport.x,
            inViewport.y,
            inViewport.z,
            inViewport.w,
            0.0f,
            1.0f
        );
        cmdList.setScissor(
            static_cast<int32_t>(inViewport.x),
            static_cast<int32_t>(inViewport.y),
            static_cast<uint32_t>(inViewport.z),
            static_cast<uint32_t>(inViewport.w)
        );
    }

    uint2 dispatchGroupCountFor(uint2 extent, uint2 groupSize)
    {
        return uint2(
            std::max((extent.x + groupSize.x - 1u) / groupSize.x, 1u),
            std::max((extent.y + groupSize.y - 1u) / groupSize.y, 1u)
        );
    }

    AttachmentFormats* getColorAttachmentFormats(rhi::TextureFormat colorFormat)
    {
        switch (colorFormat)
        {
        case rhi::TextureFormat::BGRA8_UNORM: return AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::BGRA8_UNORM>();
        case rhi::TextureFormat::RGBA8_UNORM: return AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGBA8_UNORM>();
        case rhi::TextureFormat::BGRA8_SRGB: return AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::BGRA8_SRGB>();
        case rhi::TextureFormat::RGBA8_SRGB: return AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGBA8_SRGB>();
        case rhi::TextureFormat::RGB10A2_UNORM: return AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGB10A2_UNORM>();
        case rhi::TextureFormat::RGBA16_SFLOAT: return AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGBA16_SFLOAT>();
        default:
            assert(false && "Unsupported color attachment format");
            return nullptr;
        }
    }

    rg::TextureHandle getOrImportTexture(
        rg::RenderGraph::Builder& builder,
        HString key,
        rhi::TextureView* view,
        rhi::ResourceState defaultState)
    {
        rg::Blackboard& blackboard = builder.getBlackboard();
        rg::TextureHandle handle = blackboard.get<rg::TextureHandle>(key);
        if (!handle.isValid())
        {
            handle = builder.importTexture(key, view, defaultState);
            blackboard.put(key, handle);
        }
        return handle;
    }

    rg::BufferHandle getOrImportBuffer(
        rg::RenderGraph::Builder& builder,
        HString key,
        rhi::Buffer* buffer)
    {
        rg::Blackboard& blackboard = builder.getBlackboard();
        rg::BufferHandle handle = blackboard.get<rg::BufferHandle>(key);
        if (!handle.isValid())
        {
            handle = builder.importBuffer(key, buffer);
            blackboard.put(key, handle);
        }
        return handle;
    }
}
