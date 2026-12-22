#include <RenderBase/Proxy/GeometryProxy.h>
#include <RenderBase/RenderBackend.h>

namespace hyp
{
    GeometryProxy::GeometryProxy(
        VertexAttributeMask vertexAttributeMask,
        VertexEncoding vertexEncoding,
        std::vector<uint8_t> vertexData,
        std::vector<uint64_t>&& vertexBindingOffsets,
        std::vector<uint8_t> indexData,
        rhi::IndexType indexType,
        std::vector<Section>&& sections
    ) : mVertexAttributeMask(vertexAttributeMask),
        mVertexEncoding(vertexEncoding),
        mVertexBindingOffsets(std::move(vertexBindingOffsets)),
        mIndexType(indexType),
        mSections(std::move(sections))
    {
        assert(!indexData.empty());
        mIndexOffset = (vertexData.size() + 15) & ~15; // 对齐到16字节，满足vertex buffer和index buffer的对齐要求

        // 再按 4 字节对齐一次——Visualization 的 wireframeGeometry 把这块 buffer 整个当 uint 数组
        // 读(见 VisualizationRenderData::draw()), Uint16 索引数量为奇数时最后一个索引所在的那个
        // uint word 只有低 16 位是真实数据, 不补齐到 4 字节边界会读出这块 buffer 分配范围之外
        indexData.resize((indexData.size() + 3) & ~size_t(3));
        uint64_t totalSize = mIndexOffset + indexData.size();
        rhi::BufferDesc bufferDesc;
        bufferDesc.size = totalSize;
        bufferDesc.usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::Index | rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
        mBuffer = getRenderBackend().getDevice().createBuffer(bufferDesc, rhi::MemoryType::Gpu_Only);

        mCachedBuffers.resize(mVertexBindingOffsets.size(), mBuffer.get());

        if (!vertexData.empty())
            mPendingUploads.emplace_back(std::move(vertexData), 0);
        mPendingUploads.emplace_back(std::move(indexData), mIndexOffset);
        markNeedsPrepare();
    }

    GeometryProxy::~GeometryProxy() noexcept
    {
        getRenderBackend().getDeferredTaskQueue().push(
            [buffer = std::move(mBuffer)]() mutable
            {
                buffer = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    bool GeometryProxy::prepare(rhi::CommandList& cmdList)
    {
        if (!mPendingUploads.empty())
        {
            flushUploads(cmdList);
        }
        return mPendingUploads.empty();
    }

    void GeometryProxy::bind(rhi::CommandList& cmdList) const noexcept
    {
        if (!mCachedBuffers.empty())
            cmdList.bindVertexBuffers(0, mCachedBuffers, mVertexBindingOffsets);
        cmdList.bindIndexBuffer(mBuffer, mIndexOffset, mIndexType);
    }

    void GeometryProxy::draw(rhi::CommandList& cmdList, uint32_t sectionIdx, uint32_t instanceCount, uint32_t firstInstance) const noexcept
    {
        assert(sectionIdx < mSections.size());
        const auto& section = mSections[sectionIdx];
        cmdList.drawIndexed(section.indexCount, instanceCount, section.firstIndex, section.vertexOffset, firstInstance);
    }

    void GeometryProxy::flushUploads(rhi::CommandList& cmdList)
    {
        assert(!mPendingUploads.empty());

        auto& stagingAllocator = getRenderBackend().getStagingAllocator();
        const size_t maxChunkSize = stagingAllocator.getMaxChunkSize();

        struct StagedCopy
        {
            const rhi::Buffer* buffer;
            rhi::BufferCopyRegion region;
        };
        std::vector<StagedCopy> stagedCopies;
        size_t completedCount = 0;
        bool budgetExhausted = false;

        for (PendingUpload& upload : mPendingUploads)
        {
            while (upload.uploaded < upload.data.size())
            {
                const size_t chunkBytes = std::min(upload.data.size() - upload.uploaded, maxChunkSize);
                std::optional<StagingAllocation> allocation = stagingAllocator.tryAllocate(chunkBytes);
                if (!allocation)
                {
                    budgetExhausted = true;
                    break;
                }

                std::memcpy(allocation->mappedData, upload.data.data() + upload.uploaded, chunkBytes);
                rhi::BufferCopyRegion region;
                region.srcOffset = allocation->offset;
                region.dstOffset = upload.offset + upload.uploaded;
                region.size = chunkBytes;
                stagedCopies.push_back({ allocation->buffer, region });
                upload.uploaded += chunkBytes;
            }

            if (budgetExhausted)
                break;

            upload.data.clear();
            upload.data.shrink_to_fit();
            completedCount++;
        }

        if (stagedCopies.empty())
            return;

        rhi::BufferBarrier preBarrier;
        preBarrier.buffer = mBuffer;
        preBarrier.offset = 0;
        preBarrier.size = rhi::kWholeBuffer;
        preBarrier.oldState = rhi::ResourceState::Vertex_Attachment | rhi::ResourceState::Index_Attachment | rhi::ResourceState::Shader_Storage_Read;
        preBarrier.newState = rhi::ResourceState::Transfer_Dst;
        cmdList.insertBarriers({ &preBarrier, 1 });

        for (const StagedCopy& stagedCopy : stagedCopies)
            cmdList.copyBuffer(stagedCopy.buffer, mBuffer, { &stagedCopy.region, 1 });

        mPendingUploads.erase(mPendingUploads.begin(), mPendingUploads.begin() + completedCount);

        rhi::BufferBarrier postBarrier;
        postBarrier.buffer = mBuffer;
        postBarrier.offset = 0;
        postBarrier.size = rhi::kWholeBuffer;
        postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
        postBarrier.newState = rhi::ResourceState::Vertex_Attachment | rhi::ResourceState::Index_Attachment | rhi::ResourceState::Shader_Storage_Read;
        cmdList.insertBarriers({ &postBarrier, 1 });
    }

}
