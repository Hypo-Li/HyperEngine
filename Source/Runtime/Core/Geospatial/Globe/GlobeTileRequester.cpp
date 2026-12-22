#include "GlobeTileRequester.h"
#include "../GeoMath.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <numbers>

namespace hyp
{
    namespace
    {
        // 下载失败后首次等待多少帧再重试, 之后每失败一次翻倍, 最多等 kRetryMaxFrames 帧
        constexpr uint64_t kRetryBaseFrames = 60;
        constexpr uint64_t kRetryMaxFrames = 3600;
    }

    // 列出需要永不淘汰的瓦片: 级别小于 pinnedLevelCount 并且可能存在的全部瓦片(第 0 级只有 2 块, 第 1 级 8 块……)。
    GlobeTileRequester::GlobeTileRequester(const GlobeTileRequesterDesc& desc, GlobeTilePool& targets, GlobeTilePool* sources) :
        mProjection(desc.projection),
        mMaxLevel(getGlobeMaxLevel(desc.projection, desc.sourceMaxLevel)),
        mTargets(targets),
        mSources(sources)
    {
        for (uint32_t level = 0; level < desc.pinnedLevelCount; ++level)
        {
            for (uint32_t y = 0; y < getGlobeTileCountY(level); ++y)
            {
                for (uint32_t x = 0; x < getGlobeTileCountX(level); ++x)
                {
                    const GlobeTileCoord coord{ level, x, y };
                    if (mayExist(coord))
                        mPinnedCoords.push_back(coord);
                }
            }
        }
    }

    bool GlobeTileRequester::getMercatorSources(const GlobeTileCoord& target, MercatorSources& sources) const
    {
        auto it = mSourcesCache.find(target);
        if (it == mSourcesCache.end())
        {
            CachedSources cached{};
            cached.valid = calculateMercatorSources(target, kMercatorMaxSourceRows, cached.sources);
            it = mSourcesCache.emplace(target, cached).first;
        }
        if (!it->second.valid)
            return false;
        sources = it->second.sources;
        return true;
    }

    bool GlobeTileRequester::mayExist(const GlobeTileCoord& coord) const
    {
        if (coord.level > mMaxLevel)
            return false;

        if (mProjection == ImageryProjection::Geodetic)
            return !mMissing.contains(coord);

        MercatorSources sources;
        if (!getMercatorSources(coord, sources))
            return false;
        for (uint32_t row = 0; row < sources.rowCount; ++row)
        {
            if (mMissing.contains(GlobeTileCoord{ sources.level, sources.column, sources.firstRow + row }))
                return false;
        }
        return true;
    }

    bool GlobeTileRequester::isBackingOff(const GlobeTileCoord& coord) const
    {
        const auto it = mFailures.find(coord);
        return it != mFailures.end() && it->second.retryAtFrame > mTargets.getFrame();
    }

    bool GlobeTileRequester::isRequestable(const GlobeTileCoord& coord) const
    {
        return mayExist(coord) && !mTargets.isResident(coord) && !isBackingOff(coord);
    }

    void GlobeTileRequester::addDemand(const GlobeTileCoord& tile, double viewKey, bool awaited)
    {
        mDemands.push_back(Demand{ tile, viewKey, awaited });
    }

    void GlobeTileRequester::recordLoaded(const GlobeTileCoord& coord)
    {
        mFailures.erase(coord);
    }

    void GlobeTileRequester::recordMissing(const GlobeTileCoord& coord)
    {
        if (mMissing.insert(coord).second)
            ++mMissingVersion;
    }

    void GlobeTileRequester::recordFailure(const GlobeTileCoord& coord)
    {
        FailureRecord& record = mFailures[coord];
        ++record.count;

        uint64_t delay = kRetryBaseFrames;
        for (uint32_t i = 1; i < record.count && delay < kRetryMaxFrames; ++i)
            delay *= 2;
        record.retryAtFrame = mTargets.getFrame() + std::min(delay, kRetryMaxFrames);
    }

    void GlobeTileRequester::endFrame()
    {
        mAdmitted.clear();
        mPlannedSources.clear();
    }

    // 优先级比较, 依次看: 档次(小的优先) → 级别差(大的优先, 越糊越急) → 视图键(小的优先, 越靠近视野中心越急) → 级别(浅的优先)
    bool GlobeTileRequester::isBetter(const Candidate& a, const Candidate& b)
    {
        if (a.tier != b.tier)
            return a.tier < b.tier;
        if (a.levelDelta != b.levelDelta)
            return a.levelDelta > b.levelDelta;
        if (a.viewKey != b.viewKey)
            return a.viewKey < b.viewKey;
        return a.tile.level < b.tile.level;
    }

    // 提出一个候选请求; 同一块瓦片已经有候选时, 只在新的更优时才替换
    void GlobeTileRequester::offer(const GlobeTileCoord& tile, Tier tier, uint32_t levelDelta, double viewKey)
    {
        const Candidate candidate{ tile, tier, levelDelta, viewKey };
        const auto [it, inserted] = mBest.try_emplace(tile, candidate);
        if (!inserted && isBetter(candidate, it->second))
            it->second = candidate;
    }

    // 分三个阶段: ① 收集候选 ② 排序 ③ 按槽位还能接收的名额依次"准入"。
    void GlobeTileRequester::plan(std::vector<GlobeTileCoord>& wanted)
    {
        mBest.clear();

        // 阶段 ①-a: 永不淘汰的低级别底图瓦片, 还没到的最先请求
        for (const GlobeTileCoord& pinned : mPinnedCoords)
        {
            if (isRequestable(pinned))
                offer(pinned, Tier::Pinned, 0, 0.0);
        }

        // 阶段 ①-b: 逐条处理视图的需求。先看这块瓦片现在能用什么数据画(resolve), levelDelta 是"画着的数据比想要的粗几级";
        // 一点数据都没有(连祖先都没驻留)时记为 level + 1, 比任何真实的级别差都大, 因为这是最糟糕的情况(会画空白)。
        for (const Demand& demand : mDemands)
        {
            const GlobeTileBinding binding = mTargets.resolve(demand.tile);
            const uint32_t levelDelta = binding.slot == kInvalidGlobeTileSlot ? demand.tile.level + 1 : binding.levelDelta;

            if (levelDelta > 0)
            {
                // 画着的是更粗的祖先: 请求这块瓦片本身补上细节
                if (isRequestable(demand.tile))
                    offer(demand.tile, Tier::Fill, levelDelta, demand.viewKey);

                // 级别差达到 2 以上说明画面很糊, 在最细的瓦片到位前先请求它的父瓦片(中间级别)改善画面。
                // 被等待的瓦片(awaited)已经有后代顶替, 不需要这条。
                if (!demand.awaited && levelDelta >= 2 && demand.tile.level > 0)
                {
                    const GlobeTileCoord parent = demand.tile.parent();
                    if (isRequestable(parent))
                        offer(parent, Tier::Fill, levelDelta, demand.viewKey);
                }
            }
            else if (demand.tile.level > 0)
            {
                // 这块瓦片自己的数据已经有了: 只把父瓦片作为缩小视角时的后备顺带保留, 优先级最低
                const GlobeTileCoord parent = demand.tile.parent();
                if (isRequestable(parent))
                    offer(parent, Tier::Retain, 0, demand.viewKey);
            }
        }
        mDemands.clear();

        // 阶段 ②: 把去重后的候选按优先级排序
        mSorted.clear();
        mSorted.reserve(mBest.size());
        for (const auto& [tile, candidate] : mBest)
            mSorted.push_back(candidate);
        std::sort(mSorted.begin(), mSorted.end(), isBetter);

        // 阶段 ③: 目标数组本帧最多还能接收 budget 个新瓦片(空闲槽位加可淘汰槽位)。按优先级逐个"准入":
        // 准入成功的会把需要下载的瓦片追加进 wanted(墨卡托时是目标瓦片的源瓦片); 本来就不可用的(已驻留、在退避期等)跳过;
        // 墨卡托源池装不下时(PoolFull)立即停止, 因为后面优先级更低的目标也不该抢这个池子。
        wanted.clear();
        const uint32_t budget = mTargets.getAvailableSlotCount();
        uint32_t admitted = 0;
        for (const Candidate& candidate : mSorted)
        {
            if (admitted >= budget)
                break;

            const GlobeTileRequestResult result = admit(candidate.tile, wanted);
            if (result == GlobeTileRequestResult::PoolFull)
                break;
            if (result == GlobeTileRequestResult::Requested)
                ++admitted;
        }
    }

    GlobeTileRequestResult GlobeTileRequester::admit(const GlobeTileCoord& target, std::vector<GlobeTileCoord>& requests)
    {
        if (mTargets.isResident(target))
            return GlobeTileRequestResult::Skipped;

        if (mProjection == ImageryProjection::Geodetic)
        {
            if (!mayExist(target) || isBackingOff(target))
                return GlobeTileRequestResult::Skipped;
            requests.push_back(target);
            return GlobeTileRequestResult::Requested;
        }

        MercatorSources sources;
        if (!getMercatorSources(target, sources))
            return GlobeTileRequestResult::Skipped;

        std::array<GlobeTileCoord, kMercatorMaxSourceRows> missing;
        uint32_t missingCount = 0;
        uint32_t toProtect = 0;
        for (uint32_t row = 0; row < sources.rowCount; ++row)
        {
            const GlobeTileCoord source{ sources.level, sources.column, sources.firstRow + row };
            const uint32_t slot = mSources->find(source);
            if (slot != kInvalidGlobeTileSlot)
            {
                if (!mSources->isSlotProtected(slot))
                    ++toProtect;
                continue;
            }
            if (mMissing.contains(source) || isBackingOff(source))
                return GlobeTileRequestResult::Skipped;
            if (!mPlannedSources.contains(source))
                missing[missingCount++] = source;
        }

        const uint32_t required = mSources->countProtected() + toProtect
            + static_cast<uint32_t>(mPlannedSources.size()) + missingCount;
        if (required > mSources->getSlotCount())
            return GlobeTileRequestResult::PoolFull;

        for (uint32_t row = 0; row < sources.rowCount; ++row)
            mSources->markDrawn(mSources->find(GlobeTileCoord{ sources.level, sources.column, sources.firstRow + row }));
        for (uint32_t i = 0; i < missingCount; ++i)
        {
            mPlannedSources.insert(missing[i]);
            requests.push_back(missing[i]);
        }
        mAdmitted.push_back(target);
        return GlobeTileRequestResult::Requested;
    }

    double GlobeTileRequester::computeViewKey(const GlobeTileCoord& tile, const double3& cameraPosition, const float3* cameraDirection)
    {
        const GlobeTileRange range = getGlobeTileRange(tile);
        const double3 center = geoToEcef(Ellipsoid::wgs84(), GeoCoord{
            0.5 * (range.westDeg + range.eastDeg), 0.5 * (range.southDeg + range.northDeg), 0.0
        });

        const double3 toTile = center - cameraPosition;
        const double distance = glm::length(toTile);
        if (distance < 1.0e-6)
            return 0.0;
        if (!cameraDirection)
            return distance;

        const double cosAngle = glm::dot(toTile / distance, double3(*cameraDirection));
        return (1.0 - cosAngle) * distance;
    }
}
