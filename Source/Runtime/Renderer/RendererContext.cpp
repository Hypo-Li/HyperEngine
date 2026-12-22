#include <Renderer/RendererContext.h>
#include <Renderer/SceneView.h>
#include <Renderer/Globe/GlobeLayer.h>

namespace hyp
{
    namespace
    {
        rhi::BindGroupLayoutEntry makeReadOnlyStorageBufferEntry(uint32_t binding, rhi::ShaderStage stageFlags)
        {
            rhi::BindGroupLayoutEntry entry;
            entry.binding = binding;
            entry.type = rhi::BindingType::Storage_Buffer;
            entry.access = rhi::BindingAccess::Read_Only;
            entry.count = 1;
            entry.stageFlags = stageFlags;
            return entry;
        }

        std::vector<rhi::BindGroupLayoutEntry> makeVertexLayoutBindGroupEntries(uint32_t entryCount)
        {
            std::vector<rhi::BindGroupLayoutEntry> entries;
            entries.push_back(makeReadOnlyStorageBufferEntry(0, rhi::ShaderStage::All));
            entries.push_back(makeReadOnlyStorageBufferEntry(1, rhi::ShaderStage::Vertex | rhi::ShaderStage::Compute));
            for (uint32_t binding = 2; binding < entryCount; ++binding)
                entries.push_back(makeReadOnlyStorageBufferEntry(binding, rhi::ShaderStage::All));
            return entries;
        }

        TRefCountPtr<rhi::BindGroupLayout> makeVertexLayoutBindGroupLayout(BindGroupLayoutCache& cache, uint32_t entryCount)
        {
            return cache.getOrCreate(makeVertexLayoutBindGroupEntries(entryCount));
        }
    }

    RendererContext::RendererContext(RenderBackend& renderBackend) :
        mRenderBackend(renderBackend),
        mViewDataManager(renderBackend),
        mIndicesBuffer(renderBackend)
    {
        initGlobalPipelineLayout();

        auto& bindGroupLayoutCache = mRenderBackend.getBindGroupLayoutCache();
        mInstanceDataBindGroupLayout = createInstanceDataBindGroupLayout(bindGroupLayoutCache);
        mStaticMeshBindGroupLayout = createStaticMeshBindGroupLayout(bindGroupLayoutCache);
        mSkeletalBindGroupLayout = createSkeletalBindGroupLayout(bindGroupLayoutCache);
        mQuadBindGroupLayout = createQuadBindGroupLayout(bindGroupLayoutCache);
        mSplineBindGroupLayout = createSplineBindGroupLayout(bindGroupLayoutCache);
        mDecalBindGroupLayout = createDecalBindGroupLayout(bindGroupLayoutCache);
        mGlobeBindGroupLayout = createGlobeBindGroupLayout(bindGroupLayoutCache);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createInstanceDataBindGroupLayout(BindGroupLayoutCache& cache)
    {
        const rhi::BindGroupLayoutEntry entries[] = {
            makeReadOnlyStorageBufferEntry(0, rhi::ShaderStage::All),
        };
        return cache.getOrCreate(entries);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createStaticMeshBindGroupLayout(BindGroupLayoutCache& cache)
    {
        return makeVertexLayoutBindGroupLayout(cache, 3);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createSkeletalBindGroupLayout(BindGroupLayoutCache& cache)
    {
        return makeVertexLayoutBindGroupLayout(cache, 4);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createQuadBindGroupLayout(BindGroupLayoutCache& cache)
    {
        return makeVertexLayoutBindGroupLayout(cache, 4);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createSplineBindGroupLayout(BindGroupLayoutCache& cache)
    {
        return makeVertexLayoutBindGroupLayout(cache, 4);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createDecalBindGroupLayout(BindGroupLayoutCache& cache)
    {
        return makeVertexLayoutBindGroupLayout(cache, 2);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createGlobeBindGroupLayout(BindGroupLayoutCache& cache)
    {
        std::vector<rhi::BindGroupLayoutEntry> entries = makeVertexLayoutBindGroupEntries(3);

        for (uint32_t i = 0; i < kMaxGlobeImageryLayers; ++i)
        {
            rhi::BindGroupLayoutEntry imageryEntry;
            imageryEntry.binding = 3 + i;
            imageryEntry.type = rhi::BindingType::Sampled_Texture;
            imageryEntry.access = rhi::BindingAccess::Read_Only;
            imageryEntry.count = 1;
            imageryEntry.textureViewType = rhi::TextureViewType::Texture_View_2D_Array;
            imageryEntry.stageFlags = rhi::ShaderStage::Fragment;
            entries.push_back(imageryEntry);
        }

        rhi::BindGroupLayoutEntry samplerEntry;
        samplerEntry.binding = 3 + kMaxGlobeImageryLayers;
        samplerEntry.type = rhi::BindingType::Sampler;
        samplerEntry.count = 1;
        samplerEntry.samplerBindingType = rhi::SamplerBindingType::Filtering;
        samplerEntry.stageFlags = rhi::ShaderStage::Vertex | rhi::ShaderStage::Fragment;
        entries.push_back(samplerEntry);

        rhi::BindGroupLayoutEntry elevationEntry;
        elevationEntry.binding = 4 + kMaxGlobeImageryLayers;
        elevationEntry.type = rhi::BindingType::Sampled_Texture;
        elevationEntry.access = rhi::BindingAccess::Read_Only;
        elevationEntry.count = 1;
        elevationEntry.textureViewType = rhi::TextureViewType::Texture_View_2D_Array;
        elevationEntry.stageFlags = rhi::ShaderStage::Vertex;
        entries.push_back(elevationEntry);

        return cache.getOrCreate(entries);
    }

    TRefCountPtr<rhi::BindGroupLayout> RendererContext::createVertexLayoutBindGroupLayout(BindGroupLayoutCache& cache, VertexLayoutType vertexLayoutType)
    {
        switch (vertexLayoutType)
        {
        case VertexLayoutType::Static_Mesh: return createStaticMeshBindGroupLayout(cache);
        case VertexLayoutType::Skeletal_Mesh: return createSkeletalBindGroupLayout(cache);
        case VertexLayoutType::Quad: return createQuadBindGroupLayout(cache);
        case VertexLayoutType::Decal: return createDecalBindGroupLayout(cache);
        case VertexLayoutType::Spline_Mesh: return createSplineBindGroupLayout(cache);
        case VertexLayoutType::Globe: return createGlobeBindGroupLayout(cache);
        case VertexLayoutType::Unknown: break;
        }
        assert(false && "Invalid VertexLayoutType");
        return createStaticMeshBindGroupLayout(cache);
    }

    std::vector<const rhi::Buffer*> RendererContext::makeVertexLayoutBuffers(
        std::span<const rhi::Buffer* const> sceneBuffers,
        std::span<const rhi::Buffer* const> layoutBuffers)
    {
        std::vector<const rhi::Buffer*> buffers(sceneBuffers.begin(), sceneBuffers.end());
        buffers.insert(buffers.end(), layoutBuffers.begin(), layoutBuffers.end());
        return buffers;
    }

    void RendererContext::writeVertexLayoutBuffers(rhi::BindGroup& bindGroup, std::span<const rhi::Buffer* const> buffers)
    {
        std::vector<rhi::BufferBindingInfo> bufferInfos(buffers.size());
        std::vector<rhi::BindGroupEntry> entries(buffers.size());
        for (size_t i = 0; i < buffers.size(); ++i)
        {
            bufferInfos[i] = { buffers[i], 0, rhi::kWholeBuffer };
            entries[i].binding = static_cast<uint32_t>(i);
            entries[i].type = rhi::BindingType::Storage_Buffer;
            entries[i].buffers = { &bufferInfos[i], 1 };
        }
        bindGroup.update(entries);
    }

    void RendererContext::initGlobalPipelineLayout()
    {
        PipelineCache::PipelineLayoutKey pipelineLayoutKey;

        auto& globalBindings = mRenderBackend.getGlobalBindings();
        mGlobalDataBindGroupLayout = &globalBindings.getGlobalDataBindGroup().getLayout();
        pipelineLayoutKey.bindGroupLayouts[0] = mGlobalDataBindGroupLayout;

        pipelineLayoutKey.bindGroupLayouts[1] = &mViewDataManager.getBindGroupLayout();

        pipelineLayoutKey.bindGroupLayouts[2] = nullptr;
        pipelineLayoutKey.bindGroupLayouts[3] = nullptr;

        mGlobalPipelineLayout = mRenderBackend.getPipelineCache().getOrCreateLayout(pipelineLayoutKey);
    }

}
