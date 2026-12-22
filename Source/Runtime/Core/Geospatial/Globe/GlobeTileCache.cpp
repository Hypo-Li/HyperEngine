#include "GlobeTileCache.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace hyp
{
    namespace
    {
        GlobeTileRequesterDesc makeRequesterDesc(const GlobeTileCacheDesc& desc)
        {
            GlobeTileRequesterDesc requesterDesc;
            requesterDesc.projection = desc.projection;
            requesterDesc.sourceMaxLevel = desc.sourceMaxLevel;
            requesterDesc.pinnedLevelCount = desc.pinnedLevelCount;
            return requesterDesc;
        }
    }

    // 墨卡托数据额外创建一个源槽位池 mSourcePool 存放源瓦片(没有钉住槽位, 槽位数取 sourceSlotCount)。
    GlobeTileCache::GlobeTileCache(const GlobeTileCacheDesc& desc) :
        mPinnedLevelCount(desc.pinnedLevelCount),
        mRetainPixels(desc.retainPixels),
        mPool(desc.targetSlotCount),
        mSlotPixels(desc.targetSlotCount),
        mSourcePool(desc.projection == ImageryProjection::Web_Mercator ? std::make_unique<GlobeTilePool>(desc.sourceSlotCount) : nullptr),
        mSourcePixels(desc.projection == ImageryProjection::Web_Mercator ? desc.sourceSlotCount : 0),
        mRequester(makeRequesterDesc(desc), mPool, mSourcePool.get())
    {
    }

    double GlobeTileCache::getTexelScale(const GlobeTileCoord& coord) const
    {
        if (mRequester.getProjection() == ImageryProjection::Geodetic)
            return 1.0;

        const GlobeTileRange range = getGlobeTileRange(coord);
        return std::cos(0.5 * (range.southDeg + range.northDeg) * std::numbers::pi / 180.0);
    }

    GlobeTileCoord GlobeTileCache::clampToMaxLevel(GlobeTileCoord coord) const
    {
        while (coord.level > mRequester.getMaxLevel())
            coord = coord.parent();
        return coord;
    }

    GlobeTileAvailability GlobeTileCache::queryAvailability(const GlobeTileCoord& coord) const
    {
        GlobeTileAvailability availability;
        availability.mayExist = mRequester.mayExist(coord);
        availability.resident = mPool.isResident(coord);
        availability.hasResidentDescendant = !availability.resident && mPool.hasResidentDescendant(coord);
        availability.texelScale = getTexelScale(coord);
        return availability;
    }

    GlobeTileBinding GlobeTileCache::bind(const GlobeTileCoord& coord, const double3& cameraPosition, const float3& cameraDirection)
    {
        const GlobeTileBinding binding = mPool.resolve(coord);
        keep(binding, coord);

        const GlobeTileCoord requested = clampToMaxLevel(coord);
        mRequester.addDemand(requested, GlobeTileRequester::computeViewKey(requested, cameraPosition, &cameraDirection), false);
        return binding;
    }

    void GlobeTileCache::keep(const GlobeTileBinding& binding, const GlobeTileCoord& coord)
    {
        mPool.markDrawn(binding.slot);

        const GlobeTileCoord requested = clampToMaxLevel(coord);
        if (requested.level > 0)
            mPool.markRetained(requested.parent());
    }

    void GlobeTileCache::want(const GlobeTileCoord& coord, const double3& cameraPosition, const float3& cameraDirection)
    {
        const GlobeTileCoord requested = clampToMaxLevel(coord);
        mRequester.addDemand(requested, GlobeTileRequester::computeViewKey(requested, cameraPosition, &cameraDirection), true);
    }

    void GlobeTileCache::planRequests(std::vector<GlobeTileCoord>& wanted)
    {
        mRequester.plan(wanted);
    }

    uint32_t GlobeTileCache::receive(
        GlobeTileLoader::Result& result,
        GlobeTilePool& pool,
        uint32_t pinnedLevelCount,
        std::vector<GlobeTileUpload>& uploads)
    {
        switch (result.status)
        {
        case GlobeTileFetchResult::Status::Ok:
        {
            mRequester.recordLoaded(result.coord);
            if (pool.isResident(result.coord))
                return kInvalidGlobeTileSlot;

            const uint32_t slot = pool.acquire(result.coord, result.coord.level < pinnedLevelCount);
            if (slot == kInvalidGlobeTileSlot)
                return kInvalidGlobeTileSlot;
            uploads.push_back(GlobeTileUpload{ slot, std::move(result.pixels) });
            return slot;
        }
        case GlobeTileFetchResult::Status::NotFound:
        case GlobeTileFetchResult::Status::Invalid:
            mRequester.recordMissing(result.coord);
            return kInvalidGlobeTileSlot;
        case GlobeTileFetchResult::Status::Failed:
            mRequester.recordFailure(result.coord);
            return kInvalidGlobeTileSlot;
        default:
            return kInvalidGlobeTileSlot;
        }
    }

    // 帧初: 从加载器取出已经完成的瓦片(最多 workBudget 块, 限制每帧的上传量)。
    // 经纬度数据直接放进自己的槽位; 墨卡托数据到的是源瓦片, 放进源槽位池(上传到源数组), 然后再尝试创建重投影任务。
    void GlobeTileCache::beginFrame(GlobeTileLoader& loader, uint32_t workBudget, GlobeTileGpuWork& work)
    {
        work.targetUploads.clear();
        work.sourceUploads.clear();
        work.reprojectJobs.clear();

        const bool mercator = mSourcePool != nullptr;
        GlobeTilePool& arrivalPool = mercator ? *mSourcePool : mPool;
        std::vector<GlobeTileUpload>& uploads = mercator ? work.sourceUploads : work.targetUploads;
        const uint32_t pinnedLevelCount = mercator ? 0 : mPinnedLevelCount;

        for (GlobeTileLoader::Result& result : loader.drainCompleted(workBudget))
        {
            const uint32_t slot = receive(result, arrivalPool, pinnedLevelCount, uploads);
            if (slot == kInvalidGlobeTileSlot)
                continue;

            const PixelsRef& pixels = uploads.back().pixels;
            if (mercator)
            {
                mSourcePixels[slot] = mRetainPixels ? pixels : nullptr;
            }
            else
            {
                mSlotPixels[slot] = SlotPixels{};
                if (mRetainPixels)
                    mSlotPixels[slot].pixels = pixels;
            }
        }

        if (mercator)
            createReprojectJobs(workBudget, work.reprojectJobs);
    }

    // 为本帧准入的墨卡托目标瓦片创建重投影任务(最多 jobBudget 个): 一块目标所需的全部源瓦片都已驻留才能做,
    // 否则留到以后的帧。创建任务时才为目标占用槽位, 并保护源瓦片; 如果开了 retainPixels, 把源瓦片的像素引用存进目标槽位,
    // 这样源槽位日后被淘汰, 目标瓦片仍然可以在 CPU 上查询高程。
    void GlobeTileCache::createReprojectJobs(uint32_t jobBudget, std::vector<GlobeTileReprojectJob>& jobs)
    {
        for (const GlobeTileCoord& target : mRequester.getAdmitted())
        {
            if (jobs.size() >= jobBudget)
                break;
            if (mPool.isResident(target))
                continue;

            GlobeTileReprojectJob job{};
            if (!calculateMercatorSources(target, kMercatorMaxSourceRows, job.sources))
                continue;

            bool ready = true;
            for (uint32_t row = 0; row < job.sources.rowCount && ready; ++row)
            {
                job.sourceSlots[row] = mSourcePool->find(GlobeTileCoord{ job.sources.level, job.sources.column, job.sources.firstRow + row });
                ready = job.sourceSlots[row] != kInvalidGlobeTileSlot;
            }
            if (!ready)
                continue;

            job.targetSlot = mPool.acquire(target, target.level < mPinnedLevelCount);
            if (job.targetSlot == kInvalidGlobeTileSlot)
                break;

            mSlotPixels[job.targetSlot] = SlotPixels{};
            for (uint32_t row = 0; row < job.sources.rowCount; ++row)
            {
                mSourcePool->markDrawn(job.sourceSlots[row]);
                if (mRetainPixels)
                    mSlotPixels[job.targetSlot].sourcePixels[row] = mSourcePixels[job.sourceSlots[row]];
            }
            job.params = calculateMercatorReprojectParams(target, job.sources);
            jobs.push_back(job);
        }
    }

    // 把经纬度换算成各级别里的瓦片坐标和瓦片内位置, 从最深的级别往浅找第一块"已驻留且有像素"的瓦片, 在它的像素上插值得到高程。
    // 经度换算到 [0, 1) 的横向位置; 纬度换算成纵向位置(经纬度投影从北往南线性, 墨卡托用墨卡托 V)。
    // 找到的高程也算作"用到了这块瓦片", 刷新它的最近使用时间, 防止正在被查询的瓦片被淘汰。
    bool GlobeTileCache::sampleElevation(double longitudeDeg, double latitudeDeg, GlobeElevationSample& sample)
    {
        if (!mRetainPixels)
            return false;

        double longitude = std::fmod(longitudeDeg + 180.0, 360.0);
        if (longitude < 0.0)
            longitude += 360.0;
        const double unitX = longitude / 360.0;

        const bool mercator = mRequester.getProjection() == ImageryProjection::Web_Mercator;
        const double unitY = (90.0 - std::clamp(latitudeDeg, -90.0, 90.0)) / 180.0;
        const double mercatorV = calculateMercatorV(std::clamp(latitudeDeg, -kMaxMercatorLatitudeDeg, kMaxMercatorLatitudeDeg));

        for (uint32_t level = mRequester.getMaxLevel() + 1; level-- > 0;)
        {
            const uint32_t columns = getGlobeTileCountX(level);
            const uint32_t rows = getGlobeTileCountY(level);
            const double positionX = unitX * columns;
            const double positionY = unitY * rows;
            const GlobeTileCoord coord{
                level,
                std::min(static_cast<uint32_t>(positionX), columns - 1),
                std::min(static_cast<uint32_t>(positionY), rows - 1)
            };

            const uint32_t slotIndex = mPool.find(coord);
            if (slotIndex == kInvalidGlobeTileSlot)
                continue;

            const SlotPixels& slotPixels = mSlotPixels[slotIndex];
            float elevation;
            if (mercator)
            {
                if (!sampleMercatorSources(slotPixels, coord, unitX, mercatorV, elevation))
                    continue;
            }
            else
            {
                if (!slotPixels.pixels)
                    continue;
                elevation = sampleElevationTile(*slotPixels.pixels, positionX - coord.x, positionY - coord.y, true);
            }

            mPool.touch(slotIndex);
            sample.elevation = elevation;
            sample.level = level;
            sample.valid = true;
            return true;
        }
        return false;
    }

    // 墨卡托数据的高程采样: 目标瓦片本身在 CPU 上没有像素(重投影发生在 GPU), 所以直接在它所用的若干行源瓦片上做双线性插值。
    // 这些源瓦片竖着叠成一张 (行数 × 64) 行的大图, columnPosition / rowPosition 是在这张大图里的像素位置(-0.5 是纹素中心对齐)。
    bool GlobeTileCache::sampleMercatorSources(const SlotPixels& slotPixels, const GlobeTileCoord& target, double unitX, double mercatorV, float& elevation) const
    {
        constexpr uint32_t kSize = kGlobeElevationTileSize;
        constexpr size_t kTileBytes = static_cast<size_t>(kSize) * kSize * sizeof(float);

        MercatorSources sources;
        if (!calculateMercatorSources(target, kMercatorMaxSourceRows, sources))
            return false;
        for (uint32_t row = 0; row < sources.rowCount; ++row)
        {
            if (!slotPixels.sourcePixels[row] || slotPixels.sourcePixels[row]->size() != kTileBytes)
                return false;
        }

        const double worldScale = static_cast<double>(1u << sources.level);
        const double columnPosition = std::clamp((unitX * worldScale - sources.column) * kSize - 0.5, 0.0, static_cast<double>(kSize - 1));
        const double rowPosition = std::clamp(
            (mercatorV * worldScale - sources.firstRow) * kSize - 0.5, 0.0, static_cast<double>(sources.rowCount * kSize - 1));

        const uint32_t x0 = static_cast<uint32_t>(columnPosition);
        const uint32_t x1 = std::min(x0 + 1, kSize - 1);
        const uint32_t y0 = static_cast<uint32_t>(rowPosition);
        const uint32_t y1 = std::min(y0 + 1, sources.rowCount * kSize - 1);
        const float fractionX = static_cast<float>(columnPosition - x0);
        const float fractionY = static_cast<float>(rowPosition - y0);

        auto read = [&](uint32_t column, uint32_t stackedRow)
        {
            float value;
            const std::vector<uint8_t>& pixels = *slotPixels.sourcePixels[stackedRow / kSize];
            std::memcpy(&value, pixels.data() + (static_cast<size_t>(stackedRow % kSize) * kSize + column) * sizeof(float), sizeof(float));
            return value;
        };

        const float top = read(x0, y0) * (1.0f - fractionX) + read(x1, y0) * fractionX;
        const float bottom = read(x0, y1) * (1.0f - fractionX) + read(x1, y1) * fractionX;
        elevation = top * (1.0f - fractionY) + bottom * fractionY;
        return true;
    }

    // 帧末: 帧号加一(受保护标记因此自动失效), 清空本帧的准入记录; 墨卡托的源槽位池同步推进
    void GlobeTileCache::endFrame()
    {
        mPool.endFrame();
        if (mSourcePool)
            mSourcePool->endFrame();
        mRequester.endFrame();
    }
}
