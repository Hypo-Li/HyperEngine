#include <Renderer/Globe/GlobeManager.h>
#include <Renderer/RendererContext.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/RenderBaseDefines.h>
#include <RenderBase/GpuResource/SamplerCache.h>

#include <Core/Common/LogSystem.h>
#include <Core/Geospatial/GeoMath.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <numbers>
#include <unordered_map>

namespace hyp
{
    namespace
    {
        constexpr double kDegToRad = std::numbers::pi / 180.0;

        static_assert(GlobeManager::kGridSegments == kGlobeElevationTileSize - 1, "grid vertices must land on elevation texels");

        constexpr uint32_t kGridStride = GlobeManager::kGridSegments + 1;
        constexpr uint32_t kGridVertexCount = kGridStride * kGridStride;

        // 瓦片内部网格顶点的编号: 第 j 行第 i 列, 按行排列
        uint16_t gridVertexId(uint32_t i, uint32_t j)
        {
            return static_cast<uint16_t>(j * kGridStride + i);
        }

        // 裙边顶点的编号: 排在所有内部顶点之后, 每个方向 64 个, 与它所在边上的顶点一一对应(只是向下沉)
        uint16_t skirtVertexId(uint32_t side, uint32_t k)
        {
            return static_cast<uint16_t>(kGridVertexCount + side * kGridStride + k);
        }

        // side: 0 北, 1 南, 2 西, 3 东
        uint16_t edgeVertexId(uint32_t side, uint32_t k)
        {
            switch (side)
            {
            case 0: return gridVertexId(k, 0);
            case 1: return gridVertexId(k, GlobeManager::kGridSegments);
            case 2: return gridVertexId(0, k);
            default: return gridVertexId(GlobeManager::kGridSegments, k);
            }
        }

        // 1 层、1×1 的占位纹理数组, 视图是 2D 数组类型, 与真正的图层目标数组的绑定布局一致
        void createPlaceholder(
            RenderBackend& renderBackend,
            rhi::TextureFormat format,
            rhi::TextureFormat viewFormat,
            TRefCountPtr<rhi::Texture>& texture,
            TRefCountPtr<rhi::TextureView>& view)
        {
            rhi::TextureDesc desc = makeGlobeTextureArrayDesc(1, format, 1, 1);
            desc.viewFormat = viewFormat;
            texture = renderBackend.getDevice().createTexture(desc, rhi::MemoryType::Gpu_Only);

            rhi::TextureViewDesc viewDesc = rhi::makeTextureDefaultViewDesc(desc);
            viewDesc.type = rhi::TextureViewType::Texture_View_2D_Array;
            viewDesc.format = viewFormat;
            viewDesc.usage = rhi::TextureUsage::Sampled;
            view = texture->createView(viewDesc);
        }
    }

    VertexLayout GlobeManager::getVertexLayout()
    {
        return VertexLayout(VertexLayoutType::Globe, VertexAttributeMask::TexCoord0);
    }

    // 先是内部 63×63 个单元(每个两个三角形), 再是四条边的裙边(每条边 63 段, 每段两个三角形连接边上顶点和它下沉后的裙边顶点)。
    // 裙边的作用: 相邻瓦片的级别不同时边缘细节不同, 会露出细缝, 把边缘向下延伸一段盖住它。
    std::vector<uint16_t> GlobeManager::makeTileIndices()
    {
        std::vector<uint16_t> indices;
        indices.reserve(kGlobeTileIndexCount);

        for (uint32_t j = 0; j < kGridSegments; ++j)
        {
            for (uint32_t i = 0; i < kGridSegments; ++i)
            {
                const uint16_t a = gridVertexId(i, j);
                const uint16_t b = gridVertexId(i + 1, j);
                const uint16_t c = gridVertexId(i, j + 1);
                const uint16_t d = gridVertexId(i + 1, j + 1);
                indices.insert(indices.end(), { a, c, b, b, c, d });
            }
        }

        for (uint32_t side = 0; side < 4; ++side)
        {
            for (uint32_t k = 0; k < kGridSegments; ++k)
            {
                const uint16_t e0 = edgeVertexId(side, k);
                const uint16_t e1 = edgeVertexId(side, k + 1);
                const uint16_t s0 = skirtVertexId(side, k);
                const uint16_t s1 = skirtVertexId(side, k + 1);
                indices.insert(indices.end(), { e0, s0, e1, e1, s0, s1 });
            }
        }
        return indices;
    }

    GlobeTileRecord GlobeManager::makeTileRecord(
        const GlobeTileCoord& key,
        const std::array<GlobeTileBinding, kMaxGlobeImageryLayers>& imagery,
        const std::array<float, kMaxGlobeImageryLayers>& imageryOpacity,
        const GlobeTileBinding& elevation,
        const double4x4& worldMatrix,
        uint32_t instanceIndex,
        float elevationExaggeration)
    {
        const Ellipsoid ellipsoid = Ellipsoid::wgs84();
        const GlobeTileRange range = getGlobeTileRange(key);

        // 瓦片中心的经纬度, 及其在椭球面(高度 0)上的 ECEF 位置; 乘上地球对象的世界矩阵就是世界坐标。
        // WorldCoord 把双精度位置拆成"整数格子 + 格内小数",
        // 这样传给着色器的 float 不会在地球尺度(几百万米)上丢精度。
        const double lon0Deg = 0.5 * (range.westDeg + range.eastDeg);
        const double lat0Deg = 0.5 * (range.southDeg + range.northDeg);
        const double lon0 = lon0Deg * kDegToRad;
        const double lat0 = lat0Deg * kDegToRad;
        const double sinLat0 = std::sin(lat0);

        const double3 centerEcef = geoToEcef(ellipsoid, GeoCoord{ lon0Deg, lat0Deg, 0.0 });
        WorldCoord center;
        center.fromDouble3(double3(worldMatrix * double4(centerEcef, 1.0)));

        const double halfSpanLon = 0.5 * (range.eastDeg - range.westDeg) * kDegToRad;
        const double halfSpanLat = 0.5 * (range.northDeg - range.southDeg) * kDegToRad;
        // 卯酉圈曲率半径: 椭球面在这个纬度处东西方向的曲率半径, 着色器用它把经度差换算成米
        const double primeVertical = ellipsoid.semiMajorAxis / std::sqrt(1.0 - ellipsoid.getEccentricitySquared() * sinLat0 * sinLat0);

        // 裙边要垂下去多深: 网格是由平的三角形近似弯曲的地表, 一个网格段(弦长 s)在地球半径 R 上最多偏离弧面 s² / (8R),
        // 这里取两倍再加 0.1 米留余量, 保证裙边总能盖住相邻瓦片间的缝隙。地形起伏造成的额外深度由着色器按坡度另外加。
        const double segmentMeters = 2.0 * std::max(halfSpanLon, halfSpanLat) * ellipsoid.semiMajorAxis / kGridSegments;
        const double skirtMeters = 2.0 * segmentMeters * segmentMeters / (8.0 * ellipsoid.semiMajorAxis) + 0.1;

        GlobeTileRecord record;
        record.centerTile = center.tile;
        record.centerOffset = center.offset;
        record.trig = float4(
            static_cast<float>(std::sin(lon0)), static_cast<float>(std::cos(lon0)),
            static_cast<float>(sinLat0), static_cast<float>(std::cos(lat0))
        );
        record.span = float4(
            static_cast<float>(halfSpanLon), static_cast<float>(halfSpanLat),
            static_cast<float>(primeVertical), static_cast<float>(skirtMeters)
        );
        record.info = uint4(key.level, key.x, key.y, instanceIndex);
        record.imageryTransform = imagery[0].transform;
        record.elevationTransform = elevation.transform;
        record.layers = uint2(imagery[0].slot, elevation.slot);
        record.elevationExaggeration = elevationExaggeration;
        record.padding = 0.0f;
        record.neighborIndex = uint4(kNoNeighbor);
        record.neighborLevelDelta = int4(0);
        record.overlayLayers = uint4(kInvalidGlobeTileSlot);
        for (uint32_t i = 0; i < kMaxGlobeImageryLayers; ++i)
            record.imageryOpacity[i] = imageryOpacity[i];
        for (uint32_t i = 0; i < kMaxGlobeOverlayLayers; ++i)
        {
            record.overlayTransform[i] = imagery[i + 1].transform;
            record.overlayLayers[i] = imagery[i + 1].slot;
        }
        return record;
    }

    // 创建固定的 GPU 资源: 瓦片记录缓冲(kMaxViews 个视图 × 每视图 kGlobeTilesPerView 条记录)、
    // 采样器(线性过滤 + 各向异性 8 倍, 边缘取最近值, 瓦片边缘不回绕)、占位纹理和绑定组。
    // 影像和高程的纹理数组不在这里创建, 要等设置数据源时才由 GlobeLayer 创建。
    GlobeManager::GlobeManager(RenderBackend& renderBackend, std::span<const rhi::Buffer* const> sceneBuffers) :
        mRenderBackend(renderBackend),
        mSceneBuffers(sceneBuffers.begin(), sceneBuffers.end())
    {
        auto& device = renderBackend.getDevice();

        rhi::BufferDesc bufferDesc;
        bufferDesc.size = static_cast<uint64_t>(kMaxViews) * kGlobeTilesPerView * sizeof(GlobeTileRecord);
        bufferDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
        mTileBuffer = device.createBuffer(bufferDesc, rhi::MemoryType::Gpu_Only);
        mTileBuffer->setDebugName("GlobeManager.TileBuffer");

        rhi::SamplerDesc samplerDesc;
        samplerDesc.magFilter = rhi::Filter::Linear;
        samplerDesc.minFilter = rhi::Filter::Linear;
        samplerDesc.mipmapMode = rhi::MipmapMode::Linear;
        samplerDesc.addressModeU = rhi::AddressMode::Clamp_To_Edge;
        samplerDesc.addressModeV = rhi::AddressMode::Clamp_To_Edge;
        samplerDesc.addressModeW = rhi::AddressMode::Clamp_To_Edge;
        samplerDesc.anisotropyEnable = true;
        samplerDesc.maxAnisotropy = 8.0f;
        mImagerySampler = renderBackend.getSamplerCache().getOrCreate(samplerDesc);

        createPlaceholders();
        rebuildBindGroup();
    }

    void GlobeManager::createPlaceholders()
    {
        createPlaceholder(mRenderBackend, rhi::TextureFormat::RGBA8_UNORM, rhi::TextureFormat::RGBA8_SRGB, mImageryPlaceholder, mImageryPlaceholderView);
        createPlaceholder(mRenderBackend, rhi::TextureFormat::R32_SFLOAT, rhi::TextureFormat::R32_SFLOAT, mElevationPlaceholder, mElevationPlaceholderView);
    }

    std::vector<const rhi::Buffer*> GlobeManager::getBuffers(std::span<const rhi::Buffer* const> sceneBuffers) const
    {
        const rhi::Buffer* const layoutBuffers[] = { mTileBuffer.get() };
        return RendererContext::makeVertexLayoutBuffers(sceneBuffers, layoutBuffers);
    }

    // 绑定组里的条目: binding 0、1、2 是缓冲(InstanceData、索引、瓦片记录), 3 到 6 是四张影像数组, 7 是采样器, 8 是高程数组
    void GlobeManager::rebuildBindGroup()
    {
        TRefCountPtr<rhi::BindGroup> bindGroup = mRenderBackend.getDevice().createBindGroup(
            *RendererContext::createGlobeBindGroupLayout(mRenderBackend.getBindGroupLayoutCache())
        );

        const std::vector<const rhi::Buffer*> buffers = getBuffers(mSceneBuffers);
        std::vector<rhi::BufferBindingInfo> bufferInfos(buffers.size());
        const rhi::TextureView* imageryViews[kMaxGlobeImageryLayers];
        for (uint32_t i = 0; i < kMaxGlobeImageryLayers; ++i)
            imageryViews[i] = mImagery[i] ? mImagery[i]->getSampleView() : mImageryPlaceholderView.get();
        const rhi::Sampler* imagerySamplers[] = { mImagerySampler.get() };
        const rhi::TextureView* elevationViews[] = { mElevation ? mElevation->getSampleView() : mElevationPlaceholderView.get() };

        std::vector<rhi::BindGroupEntry> entries(buffers.size() + kMaxGlobeImageryLayers + 2);
        for (size_t i = 0; i < buffers.size(); ++i)
        {
            bufferInfos[i] = { buffers[i], 0, rhi::kWholeBuffer };
            entries[i].binding = static_cast<uint32_t>(i);
            entries[i].type = rhi::BindingType::Storage_Buffer;
            entries[i].buffers = { &bufferInfos[i], 1 };
        }
        for (uint32_t i = 0; i < kMaxGlobeImageryLayers; ++i)
        {
            rhi::BindGroupEntry& entry = entries[buffers.size() + i];
            entry.binding = 3 + i;
            entry.type = rhi::BindingType::Sampled_Texture;
            entry.textures = { &imageryViews[i], 1 };
        }
        rhi::BindGroupEntry& samplerEntry = entries[buffers.size() + kMaxGlobeImageryLayers];
        samplerEntry.binding = 3 + kMaxGlobeImageryLayers;
        samplerEntry.type = rhi::BindingType::Sampler;
        samplerEntry.samplers = imagerySamplers;
        rhi::BindGroupEntry& elevationEntry = entries[buffers.size() + kMaxGlobeImageryLayers + 1];
        elevationEntry.binding = 4 + kMaxGlobeImageryLayers;
        elevationEntry.type = rhi::BindingType::Sampled_Texture;
        elevationEntry.textures = elevationViews;
        bindGroup->update(entries);

        if (mBindGroup)
        {
            mRenderBackend.getDeferredTaskQueue().push(
                [oldBindGroup = std::move(mBindGroup)]() mutable
                {
                    oldBindGroup = nullptr;
                },
                kMaxFramesInFlight
            );
        }
        mBindGroup = std::move(bindGroup);
    }

    // GPU 资源不能立刻释放, 因为前几帧的命令可能还在引用它们; 交给延迟队列, 等 kMaxFramesInFlight 帧之后再真正销毁
    GlobeManager::~GlobeManager()
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [tileBuffer = std::move(mTileBuffer),
            bindGroup = std::move(mBindGroup),
            imageryPlaceholder = std::move(mImageryPlaceholder),
            imageryPlaceholderView = std::move(mImageryPlaceholderView),
            elevationPlaceholder = std::move(mElevationPlaceholder),
            elevationPlaceholderView = std::move(mElevationPlaceholderView)]() mutable
            {
                bindGroup = nullptr;
                tileBuffer = nullptr;
                imageryPlaceholderView = nullptr;
                imageryPlaceholder = nullptr;
                elevationPlaceholderView = nullptr;
                elevationPlaceholder = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    // 同一个 viewId 本帧再来要就返回同一个槽位; 新视图依次占用 0、1、2……, 满了就警告一次并返回无效槽位
    uint32_t GlobeManager::acquireViewSlot(uint32_t viewId)
    {
        for (uint32_t slot = 0; slot < mViewCount; ++slot)
        {
            if (mViewIds[slot] == viewId)
                return slot;
        }

        if (mViewCount == kMaxViews)
        {
            if (!mOverflowWarned)
            {
                LOG_WARN("GlobeManager: more than {} views draw the globe in one frame; the extra views will not draw it", kMaxViews);
                mOverflowWarned = true;
            }
            return kInvalidViewSlot;
        }

        mViewIds[mViewCount] = viewId;
        return mViewCount++;
    }

    void GlobeManager::setViewTiles(
        uint32_t slot,
        std::span<const GlobeTileCoord> tiles,
        const std::array<std::vector<GlobeTileBinding>, kMaxGlobeImageryLayers>& imagery,
        const std::array<float, kMaxGlobeImageryLayers>& imageryOpacity,
        std::span<const GlobeTileBinding> elevation,
        const double4x4& worldMatrix,
        uint32_t instanceIndex,
        float elevationExaggeration)
    {
        assert(slot < kMaxViews);
        assert(tiles.size() <= kGlobeTilesPerView);
        for (const std::vector<GlobeTileBinding>& layerBindings : imagery)
            assert(layerBindings.empty() || layerBindings.size() == tiles.size());
        assert(elevation.empty() || elevation.size() == tiles.size());

        auto& records = mPendingTiles[slot];
        records.clear();
        records.reserve(tiles.size());
        for (size_t i = 0; i < tiles.size(); ++i)
        {
            std::array<GlobeTileBinding, kMaxGlobeImageryLayers> imageryBindings;
            for (uint32_t layer = 0; layer < kMaxGlobeImageryLayers; ++layer)
            {
                if (!imagery[layer].empty())
                    imageryBindings[layer] = imagery[layer][i];
            }
            const GlobeTileBinding elevationBinding = elevation.empty() ? GlobeTileBinding{} : elevation[i];
            records.push_back(makeTileRecord(tiles[i], imageryBindings, imageryOpacity, elevationBinding, worldMatrix, instanceIndex, elevationExaggeration));
        }
        linkNeighbors(slot, tiles, records);
        mSlotSerial[slot] = ++mRecordsSerialCounter;
    }

    // 为视图里的每块瓦片找出北、南、西、东四个方向的邻居并记下它在记录缓冲里的绝对下标, 以及邻居比自己粗几级。
    // 着色器靠这些来保证相邻瓦片在共享的边上高程一致(见 GlobeTileRecord 的说明)。
    // 查找方式: 在本视图选中的瓦片里找同级的邻居坐标; 找不到说明邻居被画成了更粗的瓦片, 沿祖先链往上找, 第一个命中的就是,
    // 因为同一视图里选中的瓦片互不重叠, 命中的祖先一定与这条边相邻。级别差记为负数(邻居更粗)。
    void GlobeManager::linkNeighbors(uint32_t slot, std::span<const GlobeTileCoord> tiles, std::vector<GlobeTileRecord>& records)
    {
        std::unordered_map<GlobeTileCoord, uint32_t, GlobeTileCoordHash> indexByCoord;
        indexByCoord.reserve(tiles.size());
        for (uint32_t i = 0; i < tiles.size(); ++i)
            indexByCoord.emplace(tiles[i], i);

        const uint32_t baseIndex = slot * kGlobeTilesPerView;
        for (uint32_t i = 0; i < tiles.size(); ++i)
        {
            const GlobeTileCoord& tile = tiles[i];
            const uint32_t columnCount = getGlobeTileCountX(tile.level);
            const uint32_t rowCount = getGlobeTileCountY(tile.level);

            // 北、南、西、东; 东西方向在日期线回绕, 南北方向到极点为止
            const bool exists[4] = { tile.y > 0, tile.y + 1 < rowCount, true, true };
            const GlobeTileCoord probes[4] = {
                { tile.level, tile.x, tile.y > 0 ? tile.y - 1 : 0 },
                { tile.level, tile.x, tile.y + 1 },
                { tile.level, (tile.x + columnCount - 1) % columnCount, tile.y },
                { tile.level, (tile.x + 1) % columnCount, tile.y },
            };

            for (uint32_t direction = 0; direction < 4; ++direction)
            {
                if (!exists[direction])
                    continue;

                // 同级没有就沿祖先链往上找更粗的邻居, 绘制列表里的瓦片不重叠, 命中的一定与这条边相邻
                GlobeTileCoord probe = probes[direction];
                for (uint32_t levelDelta = 0;; ++levelDelta)
                {
                    const auto found = indexByCoord.find(probe);
                    if (found != indexByCoord.end())
                    {
                        records[i].neighborIndex[direction] = baseIndex + found->second;
                        records[i].neighborLevelDelta[direction] = -static_cast<int32_t>(levelDelta);
                        break;
                    }
                    if (probe.level == 0)
                        break;
                    probe = probe.parent();
                }
            }
        }
    }

    // 安装(或替换)一个图层的数据源: 有 fetcher 时, 图层不存在就创建(并重建绑定组), 存在就换数据源; 没有 fetcher 就销毁图层(并重建绑定组)
    void GlobeManager::setLayerSource(std::unique_ptr<GlobeLayer>& layer, GlobeLayerKind kind, GlobeLayerSource source)
    {
        ++mLayerEpoch;
        if (!source.fetcher)
        {
            if (!layer)
                return;
            layer.reset();
            rebuildBindGroup();
            return;
        }

        if (layer)
        {
            layer->setSource(std::move(source));
            return;
        }

        layer = std::make_unique<GlobeLayer>(mRenderBackend, kind, std::move(source));
        rebuildBindGroup();
    }

    void GlobeManager::setImagerySource(uint32_t index, GlobeLayerSource source)
    {
        assert(index < kMaxGlobeImageryLayers);
        if (index == 0)
        {
            mImageryOccupied.clear();
            mOccupiedSignature = 0;
        }
        setLayerSource(mImagery[index], GlobeLayerKind::Imagery, std::move(source));
    }

    void GlobeManager::setElevationSource(GlobeLayerSource source)
    {
        setLayerSource(mElevation, GlobeLayerKind::Elevation, std::move(source));
    }

    void GlobeManager::addImageryOccupied(std::span<const GlobeTileCoord> tiles)
    {
        for (const GlobeTileCoord& tile : tiles)
        {
            if (mImageryOccupied.insert(tile).second)
                mOccupiedSignature ^= GlobeTileCoordHash{}(tile);
        }
    }

    void GlobeManager::queryElevations(std::span<const double2> lonLatDeg, std::vector<GlobeElevationSample>& samples)
    {
        samples.assign(lonLatDeg.size(), GlobeElevationSample{});
        if (!mElevation)
            return;

        for (size_t i = 0; i < lonLatDeg.size(); ++i)
            mElevation->sampleElevation(lonLatDeg[i].x, lonLatDeg[i].y, samples[i]);
    }

    void GlobeManager::update()
    {
        for (std::unique_ptr<GlobeLayer>& layer : mImagery)
        {
            if (layer)
                layer->update();
        }
        if (mElevation)
            mElevation->update();
        mImageryOccupied.clear();
        mOccupiedSignature = 0;
    }

    // 每帧在命令列表里先于任何绘制执行: 先处理影像和高程两个图层, 再把所有视图本帧暂存的瓦片记录
    // 合并成一块连续的暂存数据, 按各视图的段起点(槽位 × kGlobeTilesPerView 条记录)拷贝进瓦片记录缓冲。
    // 一帧开始时视图槽位计数清零, 之后各视图的 getDrawItems 重新分配。
    void GlobeManager::prepare(rhi::CommandList& cmdList)
    {
        mViewCount = 0;

        if (!mPlaceholdersInitialized)
        {
            rhi::TextureBarrier barriers[2];
            rhi::Texture* placeholders[] = { mImageryPlaceholder.get(), mElevationPlaceholder.get() };
            for (size_t i = 0; i < 2; ++i)
            {
                barriers[i].texture = placeholders[i];
                barriers[i].range = { rhi::TextureAspect::Color, 0, 1, 0, 1 };
                barriers[i].oldState = rhi::ResourceState::None;
                barriers[i].newState = rhi::ResourceState::Shader_Sampled;
            }
            cmdList.insertBarriers({}, { barriers, 2 });
            mPlaceholdersInitialized = true;
        }

        for (std::unique_ptr<GlobeLayer>& layer : mImagery)
        {
            if (layer)
                layer->prepare(cmdList);
        }
        if (mElevation)
            mElevation->prepare(cmdList);

        size_t totalBytes = 0;
        for (const auto& records : mPendingTiles)
            totalBytes += records.size() * sizeof(GlobeTileRecord);
        if (totalBytes == 0)
            return;

        auto allocation = mRenderBackend.getStagingAllocator().forceAllocate(totalBytes);

        std::vector<rhi::BufferCopyRegion> regions;
        size_t cursor = 0;
        for (uint32_t slot = 0; slot < kMaxViews; ++slot)
        {
            auto& records = mPendingTiles[slot];
            if (records.empty())
                continue;

            const size_t byteSize = records.size() * sizeof(GlobeTileRecord);
            std::memcpy(static_cast<uint8_t*>(allocation.mappedData) + cursor, records.data(), byteSize);

            rhi::BufferCopyRegion region;
            region.srcOffset = allocation.offset + cursor;
            region.dstOffset = static_cast<uint64_t>(slot) * kGlobeTilesPerView * sizeof(GlobeTileRecord);
            region.size = byteSize;
            regions.push_back(region);

            cursor += byteSize;
            records.clear();
        }

        rhi::BufferBarrier preBarrier;
        preBarrier.buffer = mTileBuffer.get();
        preBarrier.offset = 0;
        preBarrier.size = rhi::kWholeBuffer;
        preBarrier.oldState = rhi::ResourceState::Shader_Storage_Read;
        preBarrier.newState = rhi::ResourceState::Transfer_Dst;
        cmdList.insertBarriers({ &preBarrier, 1 });

        cmdList.copyBuffer(allocation.buffer, mTileBuffer.get(), regions);

        rhi::BufferBarrier postBarrier;
        postBarrier.buffer = mTileBuffer.get();
        postBarrier.offset = 0;
        postBarrier.size = rhi::kWholeBuffer;
        postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
        postBarrier.newState = rhi::ResourceState::Shader_Storage_Read;
        cmdList.insertBarriers({ &postBarrier, 1 });
    }
}
