#include <RenderBase/Proxy/TextureProxy.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/GpuResource/TextureMipGenerator.h>

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <limits>

namespace hyp
{
    TextureProxy::TextureProxy(const rhi::TextureDesc& desc, bool dynamic) : mDynamic(dynamic)
    {
        rhi::TextureDesc actualDesc = desc;
        if (mDynamic)
        {
            const bool validFormat = desc.format == rhi::TextureFormat::RGBA8_UNORM ||
                desc.format == rhi::TextureFormat::RGBA8_SRGB || desc.format == rhi::TextureFormat::RGBA16_SFLOAT;
            if (!validFormat || desc.type != rhi::TextureType::Texture_2D || desc.samples != 1 ||
                desc.layerCount != 1 || desc.extent.x == 0 || desc.extent.y == 0 || desc.extent.z != 1 ||
                desc.mipCount == 0 || desc.mipCount > static_cast<uint32_t>(std::bit_width(std::max(desc.extent.x, desc.extent.y))) ||
                !enumHasAllFlags(desc.usage, rhi::TextureUsage::Transfer_Dst | rhi::TextureUsage::Sampled))
            {
                assert(false && "Invalid dynamic texture description");
                std::abort();
            }
            if (desc.mipCount > 1)
            {
                actualDesc.usage |= rhi::TextureUsage::Color_Attachment;
                mMipResources = std::make_unique<TextureMipResources>();
            }
        }
        auto& renderBackend = getRenderBackend();
        auto& device = renderBackend.getDevice();
        mTexture = device.createTexture(actualDesc, rhi::MemoryType::Gpu_Only);
        rhi::TextureViewDesc viewDesc = rhi::makeTextureDefaultViewDesc(actualDesc);
        mTextureView = mTexture->createView(viewDesc);
        mInitialized = false;

        if (device.getFeatures().bindless)
        {
            auto& bindlessRegistry = renderBackend.getBindlessRegistry();
            if (viewDesc.type == rhi::TextureViewType::Texture_View_2D)
                mBindlessHandle = bindlessRegistry.registerTexture2D(mTextureView);
            else if (viewDesc.type == rhi::TextureViewType::Texture_View_2D_Array)
                mBindlessHandle = bindlessRegistry.registerTexture2DArray(mTextureView);
            else if (viewDesc.type == rhi::TextureViewType::Texture_View_3D)
                mBindlessHandle = bindlessRegistry.registerTexture3D(mTextureView);
            else if (viewDesc.type == rhi::TextureViewType::Texture_View_Cube)
                mBindlessHandle = bindlessRegistry.registerTextureCube(mTextureView);
        }
    }

    TextureProxy::~TextureProxy() noexcept
    {
        auto& renderBackend = getRenderBackend();
        bool bindless = renderBackend.getDevice().getFeatures().bindless;
        TextureMipResources mipResources;
        if (mMipResources)
            mipResources = std::move(*mMipResources);
        renderBackend.getDeferredTaskQueue().push(
            [texture = std::move(mTexture),
            textureView = std::move(mTextureView),
            mipResources = std::move(mipResources),
            bindlessRegistry = bindless ? &renderBackend.getBindlessRegistry() : nullptr,
            bindlessHandle = std::move(mBindlessHandle)]() mutable
            {
                if (bindlessRegistry && bindlessHandle.isValid())
                    bindlessRegistry->unregister(bindlessHandle);
                mipResources = {};
                textureView = nullptr;
                texture = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    void TextureProxy::stageUpload(std::vector<uint8_t>&& data, uint32_t mipLevel, uint32_t baseLayer, uint32_t layerCount)
    {
        if (mDynamic)
        {
            const auto& desc = mTexture->getDesc();
            const uint64_t rowBytes = uint64_t(desc.extent.x) * rhi::getTextureFormatBlockInfo(desc.format).blockSizeInBytes;
            if (mipLevel != 0 || baseLayer != 0 || layerCount != 1 ||
                rowBytes > std::numeric_limits<uint32_t>::max() - 255u ||
                ((rowBytes + 255u) & ~uint64_t(255)) > std::numeric_limits<size_t>::max() / desc.extent.y ||
                data.size() != rowBytes * desc.extent.y)
            {
                assert(false && "Dynamic textures require a complete, tightly packed mip 0");
                return;
            }
            mPendingUploads.clear();
            PendingUpload& upload = mPendingUploads.emplace_back();
            upload.slice = { rhi::TextureAspect::Color, 0, 0, 1 };
            upload.data = std::move(data);
            markNeedsPrepare();
            return;
        }
        // flushUploads() 把 mPendingUploads 里所有条目的 copyBufferToTexture 都塞在同一对
        // pre/post barrier 之间, 中间没有互相同步——如果两条待上传条目命中同一个 subresource,
        // 会被驱动的同步校验判定为 WRITE_AFTER_WRITE hazard(两次拷贝之间没有任何依赖关系)。
        // 同一个 slice 在还没被 flush 之前又被重新 stageUpload 是可能发生的(比如同一帧内
        // 多次触发上传), 这种情况下只有最后一份数据有意义, 直接替换掉旧的待上传条目,
        // 保证同一个 slice 在 mPendingUploads 里最多只有一条, flushUploads 也就不会对同一块
        // 区域发出两次拷贝
        auto it = std::find_if(mPendingUploads.begin(), mPendingUploads.end(),
            [&](const PendingUpload& upload)
            {
                return upload.slice.mipLevel == mipLevel
                    && upload.slice.baseLayer == baseLayer
                    && upload.slice.layerCount == layerCount;
            }
        );

        PendingUpload& pendingUpload = (it != mPendingUploads.end()) ? *it : mPendingUploads.emplace_back();
        pendingUpload.slice.aspect = rhi::TextureAspect::Color;
        pendingUpload.slice.mipLevel = mipLevel;
        pendingUpload.slice.baseLayer = baseLayer;
        pendingUpload.slice.layerCount = layerCount;
        pendingUpload.nextUnit = 0;
        pendingUpload.nextRow = 0;
        pendingUpload.data = std::move(data);
        markNeedsPrepare();

        rhi::TextureFormatBlockInfo blockInfo = rhi::getTextureFormatBlockInfo(mTexture->getDesc().format);
        uint3 baseExtent = mTexture->getDesc().extent;
        uint3 textureExtent = {
            std::max(1u, baseExtent.x >> mipLevel),
            std::max(1u, baseExtent.y >> mipLevel),
            std::max(1u, baseExtent.z >> mipLevel)
        };
        uint32_t blocksPerRow = (textureExtent.x + blockInfo.blockWidth - 1) / blockInfo.blockWidth;
        uint32_t bytesPerRow = blocksPerRow * blockInfo.blockSizeInBytes;
        if (bytesPerRow % 256 == 0)
            return;

        // 对于每行字节大小不是256的倍数, 需要对齐
        // 注意: 数据按 [layer][z][row] 的顺序排列, 需要处理所有 layer
        uint32_t alignedBytesPerRow = (bytesPerRow + 255) & ~255;
        uint32_t rowPerTexture = (textureExtent.y + blockInfo.blockHeight - 1) / blockInfo.blockHeight;
        uint32_t imagesPerLayer = textureExtent.z;
        uint32_t totalImages = layerCount * imagesPerLayer;
        std::vector<uint8_t> alignedData(static_cast<size_t>(alignedBytesPerRow) * rowPerTexture * totalImages);
        for (uint32_t layer = 0; layer < layerCount; ++layer)
        {
            for (uint32_t z = 0; z < textureExtent.z; ++z)
            {
                uint32_t imageIndex = layer * imagesPerLayer + z;
                for (uint32_t y = 0; y < rowPerTexture; ++y)
                {
                    uint8_t* src = pendingUpload.data.data() + (static_cast<size_t>(imageIndex) * rowPerTexture + y) * bytesPerRow;
                    uint8_t* dst = alignedData.data() + (static_cast<size_t>(imageIndex) * rowPerTexture + y) * alignedBytesPerRow;
                    std::memcpy(dst, src, bytesPerRow);
                }
            }
        }
        pendingUpload.data.swap(alignedData);
    }

    bool TextureProxy::prepare(rhi::CommandList& cmdList)
    {
        if (!mInitialized)
        {
            rhi::TextureBarrier barrier;
            barrier.texture = mTexture;
            barrier.range = mTextureView->getDesc().range;
            barrier.oldState = rhi::ResourceState::None;
            barrier.newState = rhi::ResourceState::Shader_Sampled;
            cmdList.insertBarriers({}, { &barrier, 1 });

            mInitialized = true;
        }

        if (!mPendingUploads.empty())
        {
            flushUploads(cmdList);
            if (mDynamic && mMipResources)
                getRenderBackend().getTextureMipGenerator().generateMipChain(cmdList, *mTexture, *mMipResources,
                    rhi::ResourceState::Shader_Sampled, rhi::ResourceState::Shader_Sampled);
        }
        return mPendingUploads.empty();
    }

    void TextureProxy::flushUploads(rhi::CommandList& cmdList)
    {
        assert(!mPendingUploads.empty());

        auto& stagingAllocator = getRenderBackend().getStagingAllocator();
        if (mDynamic)
        {
            const auto& desc = mTexture->getDesc();
            const uint32_t pixelSize = rhi::getTextureFormatBlockInfo(desc.format).blockSizeInBytes;
            const uint32_t rowBytes = desc.extent.x * pixelSize;
            const uint32_t alignedRowBytes = (rowBytes + 255u) & ~255u;
            auto allocation = stagingAllocator.forceAllocate(static_cast<size_t>(alignedRowBytes) * desc.extent.y);
            const auto& data = mPendingUploads.front().data;
            if (rowBytes == alignedRowBytes)
                std::memcpy(allocation.mappedData, data.data(), data.size());
            else
            {
                for (uint32_t y = 0; y < desc.extent.y; ++y)
                    std::memcpy(static_cast<uint8_t*>(allocation.mappedData) + static_cast<size_t>(y) * alignedRowBytes,
                        data.data() + static_cast<size_t>(y) * rowBytes, rowBytes);
            }

            rhi::TextureBarrier barrier;
            barrier.texture = mTexture;
            barrier.range = mTextureView->getDesc().range;
            barrier.range.mipCount = 1;
            barrier.oldState = rhi::ResourceState::Shader_Sampled;
            barrier.newState = rhi::ResourceState::Transfer_Dst;
            cmdList.insertBarriers({}, { &barrier, 1 });
            rhi::BufferTextureCopyRegion region{};
            region.bufferOffset = allocation.offset;
            region.bytesPerRow = alignedRowBytes;
            region.rowsPerTexture = desc.extent.y;
            region.slice = mPendingUploads.front().slice;
            region.textureOffset = { 0, 0, 0 };
            region.textureExtent = desc.extent;
            cmdList.copyBufferToTexture(allocation.buffer, mTexture, { &region, 1 });
            barrier.oldState = rhi::ResourceState::Transfer_Dst;
            barrier.newState = rhi::ResourceState::Shader_Sampled;
            cmdList.insertBarriers({}, { &barrier, 1 });
            mPendingUploads.clear();
            return;
        }
        const uint32_t maxChunkSize = stagingAllocator.getMaxChunkSize();
        const uint3 baseExtent = mTexture->getDesc().extent;
        const rhi::TextureFormatBlockInfo blockInfo = rhi::getTextureFormatBlockInfo(mTexture->getDesc().format);

        struct StagedCopy
        {
            const rhi::Buffer* buffer;
            rhi::BufferTextureCopyRegion region;
        };
        std::vector<StagedCopy> stagedCopies;
        size_t completedCount = 0;
        bool budgetExhausted = false;

        for (PendingUpload& upload : mPendingUploads)
        {
            const uint32_t mipLevel = upload.slice.mipLevel;
            const uint3 textureExtent = {
                std::max(1u, baseExtent.x >> mipLevel),
                std::max(1u, baseExtent.y >> mipLevel),
                std::max(1u, baseExtent.z >> mipLevel)
            };
            const uint32_t blocksPerRow = (textureExtent.x + blockInfo.blockWidth - 1) / blockInfo.blockWidth;
            const uint32_t bytesPerRow = ((blocksPerRow * blockInfo.blockSizeInBytes) + 255) & ~255u;
            const uint32_t rowsPerImage = (textureExtent.y + blockInfo.blockHeight - 1) / blockInfo.blockHeight;
            const size_t imageBytes = static_cast<size_t>(bytesPerRow) * rowsPerImage;

            // 数据按 [layer][z][row] 排列, 一个单元是切块时不再拆开的一组图像: 数组纹理按层、3D 纹理按 z 切片,
            // 数组和 3D 同时存在时按层(每层含全部 z 切片, 此时不能再按行拆)
            const uint32_t layerCount = upload.slice.layerCount;
            const bool depthIsUnit = textureExtent.z > 1 && layerCount == 1;
            const uint32_t unitCount = depthIsUnit ? textureExtent.z : layerCount;
            const uint32_t imagesPerUnit = (textureExtent.z > 1 && layerCount > 1) ? textureExtent.z : 1u;
            const size_t unitBytes = imageBytes * imagesPerUnit;
            const bool splittable = imagesPerUnit == 1;

            while (upload.nextUnit < unitCount)
            {
                const uint32_t unit = upload.nextUnit;
                uint32_t nextUnit = unit;
                uint32_t nextRow = upload.nextRow;
                size_t dataOffset;
                size_t chunkBytes;
                rhi::BufferTextureCopyRegion region = {};
                region.bytesPerRow = bytesPerRow;
                region.slice = upload.slice;

                if (splittable && (nextRow > 0 || unitBytes > maxChunkSize))
                {
                    const uint32_t rowsPerBand = std::max(1u, maxChunkSize / bytesPerRow);
                    const uint32_t rows = std::min(rowsPerBand, rowsPerImage - nextRow);
                    const uint32_t yOffset = nextRow * blockInfo.blockHeight;
                    chunkBytes = static_cast<size_t>(rows) * bytesPerRow;
                    dataOffset = (static_cast<size_t>(unit) * rowsPerImage + nextRow) * bytesPerRow;
                    region.rowsPerTexture = rows;
                    region.textureOffset = { 0, static_cast<int>(yOffset), depthIsUnit ? static_cast<int>(unit) : 0 };
                    region.textureExtent = { textureExtent.x, std::min(rows * blockInfo.blockHeight, textureExtent.y - yOffset), 1 };
                    if (!depthIsUnit)
                        region.slice.baseLayer = upload.slice.baseLayer + unit;
                    region.slice.layerCount = 1;

                    nextRow += rows;
                    if (nextRow >= rowsPerImage)
                    {
                        nextRow = 0;
                        nextUnit = unit + 1;
                    }
                }
                else
                {
                    const uint32_t count = std::min(unitCount - unit, static_cast<uint32_t>(std::max<size_t>(1, maxChunkSize / unitBytes)));
                    chunkBytes = unitBytes * count;
                    dataOffset = unitBytes * unit;
                    region.rowsPerTexture = rowsPerImage;
                    region.textureOffset = { 0, 0, 0 };
                    region.textureExtent = textureExtent;
                    if (depthIsUnit)
                    {
                        region.textureOffset.z = static_cast<int>(unit);
                        region.textureExtent.z = count;
                    }
                    else
                    {
                        region.slice.baseLayer = upload.slice.baseLayer + unit;
                        region.slice.layerCount = count;
                    }
                    nextUnit = unit + count;
                }

                std::optional<StagingAllocation> allocation = stagingAllocator.tryAllocate(chunkBytes);
                if (!allocation)
                {
                    budgetExhausted = true;
                    break;
                }

                std::memcpy(allocation->mappedData, upload.data.data() + dataOffset, chunkBytes);
                region.bufferOffset = allocation->offset;
                stagedCopies.push_back({ allocation->buffer, region });
                upload.nextUnit = nextUnit;
                upload.nextRow = nextRow;
            }

            if (budgetExhausted)
                break;

            upload.data.clear();
            upload.data.shrink_to_fit();
            completedCount++;
        }

        if (stagedCopies.empty())
            return;

        rhi::TextureBarrier preBarrier;
        preBarrier.texture = mTexture;
        preBarrier.range = mTextureView->getDesc().range;
        preBarrier.oldState = rhi::ResourceState::Shader_Sampled;
        preBarrier.newState = rhi::ResourceState::Transfer_Dst;
        cmdList.insertBarriers({}, { &preBarrier, 1 });

        for (const StagedCopy& stagedCopy : stagedCopies)
            cmdList.copyBufferToTexture(stagedCopy.buffer, mTexture, { &stagedCopy.region, 1 });

        mPendingUploads.erase(mPendingUploads.begin(), mPendingUploads.begin() + completedCount);

        rhi::TextureBarrier postBarrier;
        postBarrier.texture = mTexture;
        postBarrier.range = mTextureView->getDesc().range;
        postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
        postBarrier.newState = rhi::ResourceState::Shader_Sampled;
        cmdList.insertBarriers({}, { &postBarrier, 1 });
    }

}
