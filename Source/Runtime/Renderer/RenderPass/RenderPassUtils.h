#pragma once
#include <Core/Common/Api.h>
#include <array>
#include <cassert>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <Renderer/RendererContext.h>

#include <RHI/BindGroup.h>
#include <RHI/CommandList.h>
#include <RHI/Pipeline.h>
#include <RenderBase/RenderGraph/RenderGraph.h>
#include <RenderBase/Shader/PassShaderUtils.h>

namespace hyp
{
    // Must match the stencil mask read in TAA.slang.
    inline constexpr uint32_t kTAAStencilBit = 0x01;

    // Must match the stencil mask read in Decal.slang.
    inline constexpr uint32_t kNoReceiveDecalStencilBit = 0x02;

    template<size_t HandleCount>
    class BindGroupCache
    {
    public:
        template <typename... Handles>
        bool needUpdate(Handles... currentHandles)
        {
            static_assert(sizeof...(Handles) == HandleCount,
                "Number of handles must match template parameter");
            std::array<uint64_t, HandleCount> currentHandleValues{ handleToUint64(currentHandles)... };
            bool changed = !mBindGroup || mLastHandles != currentHandleValues;
            if (changed)
            {
                mPendingHandles = currentHandleValues;
            }
            return changed;
        }

        template <typename WriteFn>
        void update(
            RenderBackend& renderBackend,
            const rhi::BindGroupLayout& layout,
            WriteFn&& writeCallback
        )
        {
            auto newBindGroup = renderBackend.getDevice().createBindGroup(layout);
            std::forward<WriteFn>(writeCallback)(*newBindGroup);

            if (mBindGroup)
            {
                renderBackend.getDeferredTaskQueue().push(
                    [oldGroup = std::move(mBindGroup)]() mutable { oldGroup = nullptr; },
                    kMaxFramesInFlight
                );
            }

            mBindGroup = newBindGroup;
            mLastHandles = mPendingHandles;
        }

        rhi::BindGroup* getBindGroup() const noexcept { return mBindGroup.get(); }

    private:
        // Compare unique IDs rather than raw pointers so allocator address reuse cannot cause false cache hits.
        static uint64_t handleToUint64(const rhi::Buffer* buffer) noexcept { return buffer ? buffer->getUniqueId() : 0; }
        static uint64_t handleToUint64(const rhi::TextureView* textureView) noexcept { return textureView ? textureView->getUniqueId() : 0; }
        static uint64_t handleToUint64(const rhi::Sampler* sampler) noexcept { return sampler ? sampler->getUniqueId() : 0; }
        static uint64_t handleToUint64(std::nullptr_t) noexcept { return 0; }

        TRefCountPtr<rhi::BindGroup> mBindGroup;
        std::array<uint64_t, HandleCount> mLastHandles{};
        std::array<uint64_t, HandleCount> mPendingHandles{};
    };

    // Reserves storage up front so spans inside mEntries stay valid until apply() calls BindGroup::update().
    class PassBindGroupWriter
    {
    public:
        explicit PassBindGroupWriter(std::span<const rhi::PassShaderBindingDesc> bindings) noexcept
            : mBindings(bindings)
        {
            mTextureStorage.reserve(bindings.size());
            mSamplerStorage.reserve(bindings.size());
            mBufferStorage.reserve(bindings.size());
        }

        PassBindGroupWriter& setTexture(std::string_view name, const rhi::TextureView* view)
        {
            const rhi::PassShaderBindingDesc& desc = findByName(name);
            mTextureStorage.push_back(view);

            rhi::BindGroupEntry entry;
            entry.binding = desc.binding;
            entry.type = desc.type;
            entry.index = 0;
            entry.textures = { &mTextureStorage.back(), 1 };
            mEntries.push_back(entry);
            return *this;
        }

        PassBindGroupWriter& setSampler(std::string_view name, const rhi::Sampler* sampler)
        {
            const rhi::PassShaderBindingDesc& desc = findByName(name);
            mSamplerStorage.push_back(sampler);

            rhi::BindGroupEntry entry;
            entry.binding = desc.binding;
            entry.type = desc.type;
            entry.index = 0;
            entry.samplers = { &mSamplerStorage.back(), 1 };
            mEntries.push_back(entry);
            return *this;
        }

        PassBindGroupWriter& setBuffer(std::string_view name, const rhi::Buffer* buffer, uint64_t offset = 0, uint64_t range = rhi::kWholeBuffer)
        {
            const rhi::PassShaderBindingDesc& desc = findByName(name);
            mBufferStorage.push_back(rhi::BufferBindingInfo{ buffer, offset, range });

            rhi::BindGroupEntry entry;
            entry.binding = desc.binding;
            entry.type = desc.type;
            entry.index = 0;
            entry.buffers = { &mBufferStorage.back(), 1 };
            mEntries.push_back(entry);
            return *this;
        }

        void apply(rhi::BindGroup& bindGroup) const
        {
            bindGroup.update(mEntries);
        }

    private:
        const rhi::PassShaderBindingDesc& findByName(std::string_view name) const
        {
            for (const rhi::PassShaderBindingDesc& desc : mBindings)
            {
                if (name == desc.name)
                {
                    return desc;
                }
            }
            assert(false && "PassBindGroupWriter: binding name not found in reflected PassShaderBindingDesc[]");
            return mBindings.front();
        }

        std::span<const rhi::PassShaderBindingDesc> mBindings;
        std::vector<const rhi::TextureView*> mTextureStorage;
        std::vector<const rhi::Sampler*> mSamplerStorage;
        std::vector<rhi::BufferBindingInfo> mBufferStorage;
        std::vector<rhi::BindGroupEntry> mEntries;
    };

    HYP_API GraphicsPipelineState createFullscreenPipelineState();
    GraphicsPipelineState createBillboardPipelineState();
    HYP_API GraphicsPipelineState createOpaqueMeshPipelineState(bool doubleSided, rhi::CompareOp depthCompareOp);

    // Builds the standard 4-set layout: set0=global, set1=view, set2=passOrMaterialLayout, set3=instanceLayout.
    HYP_API rhi::PipelineLayout* createRenderPassPipelineLayout(
        RendererContext& rendererContext,
        const rhi::BindGroupLayout* passOrMaterialLayout = nullptr,
        const rhi::BindGroupLayout* instanceLayout = nullptr
    );

    rhi::Pipeline* createComputePipeline(
        RendererContext& rendererContext,
        ShaderVariant shaderVariant,
        const rhi::BindGroupLayout& passLayout,
        const rhi::BindGroupLayout* instanceLayout = nullptr
    );

    // Places passLayout at set0 to avoid binding global/view sets under WebGPU binding limits.
    rhi::PipelineLayout* createStandalonePipelineLayout(
        RendererContext& rendererContext,
        const rhi::BindGroupLayout& passLayout
    );

    rhi::Pipeline* createStandaloneComputePipeline(
        RendererContext& rendererContext,
        ShaderVariant shaderVariant,
        const rhi::BindGroupLayout& passLayout
    );

    rhi::Pipeline* createStandaloneGraphicsPipeline(
        RendererContext& rendererContext,
        GraphicsPipelineState pipelineState,
        const rhi::BindGroupLayout& passLayout
    );

    template <size_t BindingCount>
    class RenderPassStage
    {
    public:
        template <typename Bytecode, typename PipelineFactory>
        void ensureInitialized(RendererContext& rendererContext, const char* name, Bytecode&& bytecode,
            std::span<const rhi::PassShaderBindingDesc> bindings, PipelineFactory&& createPipeline)
        {
            if (mPipeline)
                return;
            auto& backend = rendererContext.getRenderBackend();
            if (!mShader)
                mShader = std::make_shared<PassShader>(backend.getDevice(), name, std::forward<Bytecode>(bytecode));
            if (!mLayout)
                mLayout = createPassBindGroupLayout(backend, bindings);
            mPipeline = std::forward<PipelineFactory>(createPipeline)(mShader->getVariant(), *mLayout);
        }

        template <typename WriteFn, typename... Handles>
        rhi::BindGroup* getOrUpdateBindGroup(RenderBackend& backend, uint32_t viewId, WriteFn&& write, Handles... handles)
        {
            return getOrUpdateBindGroupForIndex(backend, viewId, 0, std::forward<WriteFn>(write), handles...);
        }

        template <typename WriteFn, typename... Handles>
        rhi::BindGroup* getOrUpdateBindGroupForIndex(
            RenderBackend& backend, uint32_t viewId, uint32_t index, WriteFn&& write, Handles... handles)
        {
            if (mCaches.size() <= viewId)
                mCaches.resize(viewId + 1);
            auto& viewCaches = mCaches[viewId];
            if (viewCaches.size() <= index)
                viewCaches.resize(index + 1);
            auto& cache = viewCaches[index];
            if (cache.needUpdate(handles...))
                cache.update(backend, *mLayout, std::forward<WriteFn>(write));
            return cache.getBindGroup();
        }

        rhi::Pipeline* pipeline() const noexcept { return mPipeline.get(); }

    private:
        std::shared_ptr<PassShader> mShader;
        TRefCountPtr<rhi::BindGroupLayout> mLayout;
        TRefCountPtr<rhi::Pipeline> mPipeline;
        std::vector<std::vector<BindGroupCache<BindingCount>>> mCaches;
    };

    // Rebinds set0 (global) and optionally set1 (view) when leaving a standalone pass that overwrites set0.
    class ScopedGlobalBindGroupRestore
    {
    public:
        ScopedGlobalBindGroupRestore(
            rg::ExecuteContext& context,
            RendererContext& rendererContext,
            rhi::PipelineBindPoint bindPoint,
            std::optional<uint32_t> viewId = std::nullopt
        ) noexcept
            : mContext(context)
            , mRendererContext(rendererContext)
            , mBindPoint(bindPoint)
            , mViewId(viewId)
        {
        }

        ~ScopedGlobalBindGroupRestore();

        ScopedGlobalBindGroupRestore(const ScopedGlobalBindGroupRestore&) = delete;
        ScopedGlobalBindGroupRestore& operator=(const ScopedGlobalBindGroupRestore&) = delete;

    private:
        rg::ExecuteContext& mContext;
        RendererContext& mRendererContext;
        rhi::PipelineBindPoint mBindPoint;
        std::optional<uint32_t> mViewId;
    };

    // Deduplicates per-frame external resource imports inside a pass setup lambda.
    rg::TextureHandle getOrImportTexture(
        rg::RenderGraph::Builder& builder,
        HString key,
        rhi::TextureView* view,
        rhi::ResourceState defaultState = rhi::ResourceState::Shader_Sampled
    );

    rg::BufferHandle getOrImportBuffer(
        rg::RenderGraph::Builder& builder,
        HString key,
        rhi::Buffer* buffer
    );

    HYP_API void setViewportAndScissor(rhi::CommandList& cmdList, float4 inViewport);
    uint2 dispatchGroupCountFor(uint2 extent, uint2 groupSize = { 8u, 8u });
    AttachmentFormats* getColorAttachmentFormats(rhi::TextureFormat colorFormat);
}
