#include <Renderer/Globe/GlobeLayer.h>

#include <RenderBase/RenderBackend.h>
#include <RenderBase/RenderBaseDefines.h>

#include <Core/Common/LogSystem.h>

#include <algorithm>
#include <bit>
#include <cstring>

namespace hyp
{
    namespace
    {
        // 每个图层每帧最多上传和重投影的瓦片数; 限制它是为了避免一帧里上传过多数据造成卡顿
        constexpr uint32_t kMaxTileWorkPerFrame = 8;
        // 从暂存缓冲拷贝到纹理时, 每行字节数要对齐到这个值
        constexpr uint32_t kStagingRowAlignment = 256;

        // 布局必须跟 Shader/Globe/ImageryReproject.slang 里的 ReprojectJob 一致
        struct GpuReprojectJob
        {
            uint32_t targetLayer;
            uint32_t rowCount;
            float uOrigin;
            float uScale;
            float rowAnchor;
            float sinLatAnchor;
            float cosLatAnchor;
            float latSpan;
            float rowsPerMercatorUnit;
            float padding[3];
            uint32_t sourceLayers[kMercatorMaxSourceRows];
        };
        static_assert(sizeof(GpuReprojectJob) == 80);

        // 把 CPU 侧的重投影任务转成 GPU 要读的紧凑结构(源槽位号数组按实际行数拷贝, 其余补零)
        GpuReprojectJob makeGpuReprojectJob(const GlobeTileReprojectJob& job)
        {
            GpuReprojectJob gpuJob{};
            gpuJob.targetLayer = job.targetSlot;
            gpuJob.rowCount = job.sources.rowCount;
            gpuJob.uOrigin = job.params.uOrigin;
            gpuJob.uScale = job.params.uScale;
            gpuJob.rowAnchor = job.params.rowAnchor;
            gpuJob.sinLatAnchor = job.params.sinLatAnchor;
            gpuJob.cosLatAnchor = job.params.cosLatAnchor;
            gpuJob.latSpan = job.params.latSpan;
            gpuJob.rowsPerMercatorUnit = job.params.rowsPerMercatorUnit;
            std::copy_n(job.sourceSlots.begin(), job.sources.rowCount, gpuJob.sourceLayers);
            return gpuJob;
        }

        uint32_t alignUp(uint32_t value, uint32_t alignment)
        {
            return (value + alignment - 1) & ~(alignment - 1);
        }
    }

    rhi::TextureDesc makeGlobeTextureArrayDesc(uint32_t slotCount, rhi::TextureFormat format, uint32_t mipCount, uint32_t tileSize)
    {
        rhi::TextureDesc desc;
        desc.type = rhi::TextureType::Texture_2D;
        desc.format = format;
        desc.extent = { tileSize, tileSize, 1 };
        desc.mipCount = mipCount;
        desc.layerCount = slotCount;
        desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage | rhi::TextureUsage::Transfer_Dst;
        return desc;
    }

    // 创建目标数组和采样视图:
    //   影像: RGBA8, 带完整 mip 链(放大缩小时平滑过渡), 采样视图按 sRGB 解释, 所以颜色在着色器里自动转线性;
    //   高程: R32_SFLOAT, 64×64, 没有 mip(高程不做 mip), 并要求缓存留住像素以支持 CPU 高程查询。
    // 墨卡托的源数组不在这里创建, 要等安装墨卡托数据源时才按需创建。
    GlobeLayer::GlobeLayer(RenderBackend& renderBackend, GlobeLayerKind kind, GlobeLayerSource source) :
        mRenderBackend(renderBackend),
        mKind(kind)
    {
        auto& device = renderBackend.getDevice();
        const bool imagery = kind == GlobeLayerKind::Imagery;

        mTileSize = imagery ? kGlobeImageryTileSize : kGlobeElevationTileSize;
        mSourceFormat = imagery ? rhi::TextureFormat::RGBA8_UNORM : rhi::TextureFormat::R32_SFLOAT;
        mPinnedLevelCount = imagery ? 1 : 0;
        mLoaderTileSize = imagery ? kGlobeImageryTileSize : 0;
        mRetainPixels = !imagery;

        rhi::BufferDesc jobBufferDesc;
        jobBufferDesc.size = sizeof(GpuReprojectJob) * kMaxTileWorkPerFrame;
        jobBufferDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
        mJobBuffer = device.createBuffer(jobBufferDesc, rhi::MemoryType::Gpu_Only);
        mJobBuffer->setDebugName(imagery ? "GlobeLayer.ImageryReprojectJobBuffer" : "GlobeLayer.ElevationReprojectJobBuffer");

        rhi::TextureDesc targetDesc = makeGlobeTextureArrayDesc(
            kGlobeLayerSlotCount, mSourceFormat, imagery ? static_cast<uint32_t>(std::bit_width(kGlobeImageryTileSize)) : 1, mTileSize);
        if (imagery)
            targetDesc.viewFormat = rhi::TextureFormat::RGBA8_SRGB;
        mTarget = createTextureArray(targetDesc);

        rhi::TextureViewDesc viewDesc = rhi::makeTextureDefaultViewDesc(targetDesc);
        if (imagery)
            viewDesc.format = rhi::TextureFormat::RGBA8_SRGB;
        viewDesc.usage = rhi::TextureUsage::Sampled;
        mSampleView = mTarget.texture->createView(viewDesc);

        setSource(std::move(source));
    }

    // GPU 资源不能立刻释放, 因为前几帧的命令可能还在引用它们; 交给延迟队列, 等 kMaxFramesInFlight 帧之后再真正销毁
    GlobeLayer::~GlobeLayer()
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [sampleView = std::move(mSampleView),
            jobBuffer = std::move(mJobBuffer),
            target = std::move(mTarget),
            source = std::move(mSource)]() mutable
            {
                sampleView = nullptr;
                jobBuffer = nullptr;
                target = GlobeTextureArray{};
                source = GlobeTextureArray{};
            },
            kMaxFramesInFlight
        );
    }

    // 创建一个纹理数组, 附带整个数组的存储视图(mip 生成和重投影的着色器写入时用)和"变化的槽位号"缓冲
    GlobeTextureArray GlobeLayer::createTextureArray(const rhi::TextureDesc& desc)
    {
        auto& device = mRenderBackend.getDevice();

        GlobeTextureArray array;
        array.texture = device.createTexture(desc, rhi::MemoryType::Gpu_Only);
        array.storageView = array.texture->createView(rhi::makeTextureDefaultViewDesc(desc));
        array.slotCount = desc.layerCount;
        array.mipCount = desc.mipCount;
        array.tileSize = desc.extent.x;

        rhi::BufferDesc dirtySlotDesc;
        dirtySlotDesc.size = static_cast<uint64_t>(desc.layerCount) * sizeof(uint32_t);
        dirtySlotDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
        array.dirtySlotBuffer = device.createBuffer(dirtySlotDesc, rhi::MemoryType::Gpu_Only);
        return array;
    }

    void GlobeLayer::createSourceArray(uint32_t slotCount)
    {
        mSource = createTextureArray(makeGlobeTextureArrayDesc(
            slotCount, mSourceFormat, static_cast<uint32_t>(std::bit_width(mTileSize)), mTileSize));
    }

    void GlobeLayer::releaseSourceArray()
    {
        if (!mSource.texture)
            return;

        mRenderBackend.getDeferredTaskQueue().push(
            [sourceArray = std::move(mSource)]() mutable
            {
                sourceArray = GlobeTextureArray{};
            },
            kMaxFramesInFlight
        );
        mSource = GlobeTextureArray{};
    }

    // 先清空旧的一切(加载器、缓存、待处理工作、变化的槽位); 墨卡托数据源才需要源数组和重投影,
    // 经纬度数据源则释放源数组; 然后按新数据源创建缓存和加载器。没有 fetcher 就只清空, 图层变成"没有数据"。
    void GlobeLayer::setSource(GlobeLayerSource source)
    {
        mLoader.reset();
        mCache.reset();
        mWork = {};
        mWanted.clear();
        mTarget.dirtySlots.clear();
        mSource.dirtySlots.clear();

        const bool mercator = source.fetcher && source.projection == ImageryProjection::Web_Mercator;
        const uint32_t sourceSlotCount = kMaxTileWorkPerFrame * kMercatorMaxSourceRows;
        if (!mercator)
            releaseSourceArray();
        else if (!mSource.texture)
            createSourceArray(sourceSlotCount);

        if (!source.fetcher)
            return;

        LOG_INFO("GlobeLayer: {} source installed (projection {}, source max level {}, format '{}')",
            mKind == GlobeLayerKind::Imagery ? "imagery" : "elevation",
            mercator ? "Web_Mercator" : "Geodetic", source.maxLevel, source.format);

        GlobeTileCacheDesc desc;
        desc.projection = source.projection;
        desc.sourceMaxLevel = source.maxLevel;
        desc.targetSlotCount = mTarget.slotCount;
        desc.sourceSlotCount = sourceSlotCount;
        desc.pinnedLevelCount = mPinnedLevelCount;
        desc.retainPixels = mRetainPixels;
        mCache = std::make_unique<GlobeTileCache>(desc);
        mLoader = std::make_unique<GlobeTileLoader>(
            std::move(source.fetcher), std::move(source.format), mLoaderTileSize, std::move(source.pixelConverter));
    }

    // 汇总本帧内容发生变化的槽位: 新上传的目标槽位、被重投影写入的目标槽位、新上传的源槽位。这些槽位需要重新生成 mip。
    void GlobeLayer::collectDirtySlots()
    {
        for (const GlobeTileUpload& upload : mWork.targetUploads)
            mTarget.dirtySlots.push_back(upload.slot);
        for (const GlobeTileReprojectJob& job : mWork.reprojectJobs)
            mTarget.dirtySlots.push_back(job.targetSlot);
        for (const GlobeTileUpload& upload : mWork.sourceUploads)
            mSource.dirtySlots.push_back(upload.slot);
    }

    void GlobeLayer::update()
    {
        mTarget.dirtySlots.clear();
        mSource.dirtySlots.clear();

        if (mCache)
        {
            mCache->planRequests(mWanted);
            mLoader->setWanted(mWanted);
            mCache->beginFrame(*mLoader, kMaxTileWorkPerFrame, mWork);
            collectDirtySlots();
            mCache->endFrame();
        }
        else
        {
            mWork = {};
        }
    }

    // 把若干块瓦片上传到纹理数组的对应槽位: 先把这些槽位切到"传输目标"状态, 每块瓦片经暂存缓冲拷贝进去
    // (逐行拷贝是因为暂存缓冲每行要对齐到 256 字节), 最后切回"可采样"状态。
    // 注意每个像素按 4 字节算: 影像是 RGBA8, 高程是一个 float, 恰好都是 4 字节。
    void GlobeLayer::uploadSlots(rhi::CommandList& cmdList, GlobeTextureArray& array, std::span<const GlobeTileUpload> uploads)
    {
        std::vector<rhi::TextureBarrier> toTransfer(uploads.size());
        std::vector<rhi::TextureBarrier> toSampled(uploads.size());
        for (size_t i = 0; i < uploads.size(); ++i)
        {
            const rhi::TextureRange range = { rhi::TextureAspect::Color, 0, 1, uploads[i].slot, 1 };
            toTransfer[i] = { array.texture.get(), range, rhi::ResourceState::Shader_Sampled, rhi::ResourceState::Transfer_Dst };
            toSampled[i] = { array.texture.get(), range, rhi::ResourceState::Transfer_Dst, rhi::ResourceState::Shader_Sampled };
        }
        cmdList.insertBarriers({}, toTransfer);

        const uint32_t tileSize = array.tileSize;
        const uint32_t rowBytes = tileSize * 4;
        const uint32_t pitch = alignUp(rowBytes, kStagingRowAlignment);
        const uint64_t stagingSize = static_cast<uint64_t>(pitch) * tileSize;

        for (const GlobeTileUpload& upload : uploads)
        {
            auto allocation = mRenderBackend.getStagingAllocator().forceAllocate(stagingSize);
            uint8_t* mapped = static_cast<uint8_t*>(allocation.mappedData);
            for (uint32_t row = 0; row < tileSize; ++row)
                std::memcpy(mapped + static_cast<uint64_t>(row) * pitch, upload.pixels->data() + static_cast<size_t>(row) * rowBytes, rowBytes);

            rhi::BufferTextureCopyRegion region;
            region.bufferOffset = allocation.offset;
            region.bytesPerRow = pitch;
            region.rowsPerTexture = tileSize;
            region.slice = { rhi::TextureAspect::Color, 0, upload.slot, 1 };
            region.textureOffset = { 0, 0, 0 };
            region.textureExtent = { tileSize, tileSize, 1 };
            cmdList.copyBufferToTexture(allocation.buffer, array.texture.get(), { &region, 1 });
        }

        cmdList.insertBarriers({}, toSampled);
    }

    // 把一块数据拷贝进一个 GPU 存储缓冲: 经暂存缓冲复制, 前后各加一个屏障, 让着色器读它的状态和传输写它的状态正确切换
    void GlobeLayer::uploadStorageBuffer(rhi::CommandList& cmdList, rhi::Buffer* buffer, const void* data, uint64_t byteSize)
    {
        auto allocation = mRenderBackend.getStagingAllocator().forceAllocate(byteSize);
        std::memcpy(allocation.mappedData, data, byteSize);

        rhi::BufferBarrier preBarrier;
        preBarrier.buffer = buffer;
        preBarrier.offset = 0;
        preBarrier.size = rhi::kWholeBuffer;
        preBarrier.oldState = rhi::ResourceState::Shader_Storage_Read;
        preBarrier.newState = rhi::ResourceState::Transfer_Dst;
        cmdList.insertBarriers({ &preBarrier, 1 });

        rhi::BufferCopyRegion region;
        region.srcOffset = allocation.offset;
        region.dstOffset = 0;
        region.size = byteSize;
        cmdList.copyBuffer(allocation.buffer, buffer, { &region, 1 });

        rhi::BufferBarrier postBarrier;
        postBarrier.buffer = buffer;
        postBarrier.offset = 0;
        postBarrier.size = rhi::kWholeBuffer;
        postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
        postBarrier.newState = rhi::ResourceState::Shader_Storage_Read;
        cmdList.insertBarriers({ &postBarrier, 1 });
    }

    void GlobeLayer::prepare(rhi::CommandList& cmdList)
    {
        auto initializeArray = [&](GlobeTextureArray& array)
        {
            if (!array.texture || array.initialized)
                return;

            rhi::TextureBarrier barrier;
            barrier.texture = array.texture.get();
            barrier.range = { rhi::TextureAspect::Color, 0, array.mipCount, 0, array.slotCount };
            barrier.oldState = rhi::ResourceState::None;
            barrier.newState = rhi::ResourceState::Shader_Sampled;
            cmdList.insertBarriers({}, { &barrier, 1 });
            array.initialized = true;
        };
        initializeArray(mTarget);
        initializeArray(mSource);

        if (!mWork.targetUploads.empty())
            uploadSlots(cmdList, mTarget, mWork.targetUploads);
        if (!mWork.sourceUploads.empty())
            uploadSlots(cmdList, mSource, mWork.sourceUploads);

        for (GlobeTextureArray* array : { &mTarget, &mSource })
        {
            if (!array->dirtySlots.empty())
                uploadStorageBuffer(cmdList, array->dirtySlotBuffer.get(), array->dirtySlots.data(), array->dirtySlots.size() * sizeof(uint32_t));
        }

        if (!mWork.reprojectJobs.empty())
        {
            std::vector<GpuReprojectJob> gpuJobs;
            gpuJobs.reserve(mWork.reprojectJobs.size());
            for (const GlobeTileReprojectJob& job : mWork.reprojectJobs)
                gpuJobs.push_back(makeGpuReprojectJob(job));
            uploadStorageBuffer(cmdList, mJobBuffer.get(), gpuJobs.data(), gpuJobs.size() * sizeof(GpuReprojectJob));
        }
    }
}
