#include "GlobeTileSelector.h"
#include "../GeoMath.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace hyp
{
    namespace
    {
        // 地平线剔除多留的角度余量(弧度), 防止地平线附近的瓦片被误剔除
        constexpr double kHorizonMarginRad = 0.01;
        // 瓦片离相机太近时距离的下限, 避免除以零
        constexpr double kMinDistanceMeters = 0.01;
        // 预算超限时最多把阈值放宽多少次, 每次乘以 kBudgetBackoffFactor
        constexpr uint32_t kMaxBudgetBackoffSteps = 10;
        constexpr float kBudgetBackoffFactor = 1.25f;
        // 尝试"放回去"(收紧阈值)时, 收紧后的结果必须不超过预算的这个比例, 防止在预算边缘来回抖动
        constexpr float kBudgetReleaseFraction = 0.85f;

        // 瓦片范围内 (u, v) 处的椭球面点, 返回 ECEF 坐标; u 从西到东, v 从北到南, 都是 0 到 1
        double3 evaluateTilePoint(const GlobeTileRange& range, double u, double v)
        {
            return geoToEcef(Ellipsoid::wgs84(), GeoCoord{
                range.westDeg + u * (range.eastDeg - range.westDeg),
                range.northDeg - v * (range.northDeg - range.southDeg),
                0.0
            });
        }
    }

    // 瓦片在局部空间(ECEF)里的包围球: 球心取瓦片中心的椭球面点, 半径取中心到四个角和四条边中点的最远距离,
    // 再放大 1% 并加 1 米留余量。地形高程不在这里, 由 elevationMargin 在剔除时另外加。结果缓存起来, 瓦片范围不会变。
    Sphered GlobeTileSelector::getBound(const GlobeTileCoord& key)
    {
        const auto it = mBounds.find(key);
        if (it != mBounds.end())
            return it->second;

        constexpr std::array<std::array<double, 2>, 8> kSamples = { {
            { 0.0, 0.0 }, { 1.0, 0.0 }, { 0.0, 1.0 }, { 1.0, 1.0 },
            { 0.5, 0.0 }, { 0.5, 1.0 }, { 0.0, 0.5 }, { 1.0, 0.5 },
        } };

        const GlobeTileRange range = getGlobeTileRange(key);
        const double3 center = evaluateTilePoint(range, 0.5, 0.5);
        double maxDistance = 0.0;
        for (const auto& sample : kSamples)
            maxDistance = std::max(maxDistance, glm::length(evaluateTilePoint(range, sample[0], sample[1]) - center));
        const Sphered bound(center, maxDistance * 1.01 + 1.0);

        mBounds.emplace(key, bound);
        return bound;
    }

    // 这块瓦片是否可以整个丢掉(连同它的所有子孙)。两道检查:
    //   1. 视锥: 包围球(加上地形高程余量)变换到世界空间后不在视锥内;
    //   2. 地平线: 相机在地球外面时, 地球自己会挡住远处的地面。比较"瓦片中心方向与相机方向的夹角减去瓦片自身的角半径"
    //      和"相机看到的地平线角度", 前者更大说明整块瓦片都在地平线以下。
    bool GlobeTileSelector::isCulled(const Context& context, const Sphered& bound) const
    {
        const double3 worldCenter = double3(context.localToWorld * double4(bound.getCenter(), 1.0));
        const double radius = bound.getRadius() + context.elevationMargin;
        if (!context.frustum->contains(Sphered(worldCenter, radius * context.scale)))
            return true;

        if (context.horizonEnabled)
        {
            const double minorAxis = Ellipsoid::wgs84().getSemiMinorAxis();
            const double cosAngle = glm::dot(bound.getCenter(), context.cameraPosition)
                / (glm::length(bound.getCenter()) * glm::length(context.cameraPosition));
            const double centerAngle = std::acos(std::clamp(cosAngle, -1.0, 1.0));
            const double tileAngle = 2.0 * std::asin(std::min(1.0, radius / (2.0 * minorAxis)));
            if (centerAngle - tileAngle > context.horizonAngle + kHorizonMarginRad)
                return true;
        }
        return false;
    }

    // 没有数据层信息时一律认为可能存在
    bool GlobeTileSelector::mayExist(const Context& context, const GlobeTileCoord& key)
    {
        return !context.availability || (*context.availability)(key).mayExist;
    }

    // 四个子瓦片里是否至少有一个可能存在; 一个都不存在就没有必要细分了(再细也没有更清晰的数据)
    bool GlobeTileSelector::anyChildMayExist(const Context& context, const GlobeTileCoord& key)
    {
        for (uint32_t quadrant = 0; quadrant < 4; ++quadrant)
        {
            if (mayExist(context, key.child(quadrant)))
                return true;
        }
        return false;
    }

    // 用 key 这块区域里已有数据的瓦片填满它: 一块瓦片(awaited)自己的数据没到、但某些后代已经有了, 就画这些后代,
    // 而不是退到更粗的祖先, 这样画面不会倒退成低分辨率。递归规则: key 自己没数据但还有后代有数据 → 拆成四个子瓦片继续;
    // 否则 key 就是一块叶子, 直接收下(它自己有数据就画自己, 没有就由 resolve 退到最近的已驻留祖先)。
    // 位于视锥外的子瓦片不用收, 瓦片数达到上限时标记 truncated 让外层放宽阈值。
    void GlobeTileSelector::emitSubstitute(Context& context, const GlobeTileCoord& key, GlobeTileSelection& selection)
    {
        if (selection.tiles.size() >= context.maxTiles)
        {
            context.truncated = true;
            return;
        }

        if (isCulled(context, getBound(key)))
            return;

        const GlobeTileAvailability availability = (*context.availability)(key);
        if (!availability.resident && availability.hasResidentDescendant)
        {
            for (uint32_t quadrant = 0; quadrant < 4; ++quadrant)
                emitSubstitute(context, key.child(quadrant), selection);
            return;
        }

        selection.tiles.push_back(key);
    }

    // 四叉树递归的主体, 对一块瓦片按顺序决定:
    //   ① 已经选满 maxTiles 块 → 放弃并标记 truncated;
    //   ② 被剔除 → 整棵子树丢掉;
    //   ③ 还没到最大级别, 并且这块瓦片的一个纹素投到屏幕上超过 maxScreenSpaceError 像素, 且子瓦片可能存在 → 递归到四个子瓦片;
    //   ④ 否则这块瓦片就是合适的细节级别: 它自己没数据但有后代有数据 → 记入 awaitedTiles 并用后代顶替; 其余情况直接选中它。
    void GlobeTileSelector::traverse(Context& context, const GlobeTileCoord& key, GlobeTileSelection& selection)
    {
        if (selection.tiles.size() >= context.maxTiles)
        {
            context.truncated = true;
            return;
        }

        const Sphered bound = getBound(key);
        if (isCulled(context, bound))
            return;

        const GlobeTileAvailability availability = context.availability ? (*context.availability)(key) : GlobeTileAvailability{};
        if (key.level < context.maxLevel)
        {
            // 一个纹素在世界里有多大(米): 第 L 级一块瓦片沿赤道张开 π / 2^L 弧度(第 0 级两块各占半个地球), 乘以长半轴得到弧长,
            // 再除以瓦片边长(纹素数); texelScale 修正墨卡托数据在高纬度被拉伸的部分。
            const double texelMeters = (std::numbers::pi / static_cast<double>(1u << key.level))
                * Ellipsoid::wgs84().semiMajorAxis / context.tileResolution * availability.texelScale;
            // 1 米在屏幕上占多少像素: 透视投影时与距离成反比(距离取到瓦片最近点, 即中心距离减去包围球半径, 并设下限防止除零),
            // 正交投影时与距离无关, 只和世界缩放有关。
            const double pixelsPerMeter = context.perspective
                ? context.pixelsPerMeterAtUnitDistance
                    / std::max(glm::length(bound.getCenter() - context.cameraPosition) - bound.getRadius(), kMinDistanceMeters)
                : context.pixelsPerMeterAtUnitDistance * context.scale;
            if (texelMeters * pixelsPerMeter > context.maxScreenSpaceError && anyChildMayExist(context, key))
            {
                for (uint32_t quadrant = 0; quadrant < 4; ++quadrant)
                    traverse(context, key.child(quadrant), selection);
                return;
            }
        }

        if (!availability.resident && availability.hasResidentDescendant)
        {
            selection.awaitedTiles.push_back(key);
            for (uint32_t quadrant = 0; quadrant < 4; ++quadrant)
                emitSubstitute(context, key.child(quadrant), selection);
            return;
        }

        selection.tiles.push_back(key);
    }

    // 用给定的阈值系数完整遍历一次: 屏幕误差阈值 = 设置值 × thresholdScale, 系数大于 1 就是放宽(画得更粗)。
    // 遍历从第 0 级的所有根瓦片(两块)开始。
    void GlobeTileSelector::selectOnce(Context& context, float thresholdScale, GlobeTileSelection& selection)
    {
        selection.tiles.clear();
        selection.awaitedTiles.clear();
        selection.occupiedTiles.clear();
        context.truncated = false;
        context.maxScreenSpaceError = context.maxScreenSpaceError * thresholdScale;
        for (uint32_t x = 0; x < getGlobeTileCountX(0); ++x)
            traverse(context, GlobeTileCoord{ 0, x, 0 }, selection);
    }

    // 估算选择结果会占用多少个缓存槽位: 画着的瓦片、它们的父瓦片(缓存会保留父瓦片作为缩放时的后备)、被等待的瓦片,
    // 再加上其他视图已经占用、本视图又没有重复用到的瓦片。结果与 slotBudget 比较。
    uint32_t GlobeTileSelector::measureCost(const GlobeTileCoordSet* occupied, GlobeTileSelection& selection, bool fillCostTiles)
    {
        GlobeTileCoordSet cost;
        cost.reserve(selection.tiles.size() * 2 + selection.awaitedTiles.size());
        for (const GlobeTileCoord& tile : selection.tiles)
        {
            cost.insert(tile);
            if (tile.level > 0)
                cost.insert(tile.parent());
        }
        for (const GlobeTileCoord& tile : selection.awaitedTiles)
            cost.insert(tile);

        if (fillCostTiles)
            selection.occupiedTiles.assign(cost.begin(), cost.end());

        uint32_t total = static_cast<uint32_t>(cost.size());
        if (occupied)
        {
            for (const GlobeTileCoord& tile : *occupied)
            {
                if (!cost.contains(tile))
                    ++total;
            }
        }
        return total;
    }

    // 入口。先把相机换算到地球局部空间并算好地平线角度, 再带着"预算退避"反复调用 selectOnce:
    //   - 从上一帧留下的阈值系数 mThresholdScale 开始选;
    //   - 超预算(瓦片数被截断, 或槽位成本超过 slotBudget)就把系数乘以 1.25 重选, 最多 10 次;
    //   - 没有超预算且系数大于 1 时, 试着收紧一档, 只有收紧后的瓦片数和成本都不超过预算的 85% 才采用,
    //     这样系数会随场景复杂度慢慢回落, 不会一直停在放宽状态, 也不会在边缘来回抖动。
    void GlobeTileSelector::select(
        const GlobeTileSelectionView& view,
        const GlobeTileSelectorSettings& settings,
        const double4x4& worldMatrix,
        const GlobeTileAvailabilityQuery* availability,
        const GlobeTileCoordSet* occupied,
        GlobeTileSelection& selection)
    {
        Context context;
        context.localToWorld = worldMatrix;
        context.scale = glm::length(double3(worldMatrix[0]));
        context.cameraPosition = double3(glm::inverse(worldMatrix) * double4(view.cameraPosition, 1.0));
        context.frustum = &view.frustum;
        context.availability = availability;
        context.pixelsPerMeterAtUnitDistance = 0.5 * view.viewportHeight * view.projectionScaleY;
        context.perspective = view.perspective;
        context.maxScreenSpaceError = settings.maxScreenSpaceError;
        context.maxLevel = std::min(settings.maxLevel, kMaxGlobeTileLevel);
        context.maxTiles = settings.maxVisibleTiles;
        context.tileResolution = static_cast<double>(std::max(settings.tileResolution, 1u));
        context.elevationMargin = std::max(static_cast<double>(settings.elevationMargin), 0.0);
        context.truncated = false;

        // 地平线角度: 相机在地球外面时, 从地心看, 相机方向与地平线之间的夹角是 acos(极半径 / 相机距离);
        // 地形可能高出椭球面, 再加上"站在地形高程上能多看到的那一圈"。相机在地球里面时不做地平线剔除。
        const double minorAxis = Ellipsoid::wgs84().getSemiMinorAxis();
        const double cameraDistance = glm::length(context.cameraPosition);
        context.horizonEnabled = cameraDistance > minorAxis;
        context.horizonAngle = context.horizonEnabled ? std::acos(minorAxis / cameraDistance) : 0.0;
        if (context.horizonEnabled)
            context.horizonAngle += std::acos(minorAxis / (minorAxis + context.elevationMargin));

        selection.cameraPosition = context.cameraPosition;

        const bool budgeted = settings.slotBudget > 0;

        const auto run = [&](float scale, GlobeTileSelection& result, bool& overBudget, uint32_t& cost)
        {
            Context runContext = context;
            selectOnce(runContext, scale, result);
            cost = budgeted ? measureCost(occupied, result, true) : 0u;
            overBudget = runContext.truncated || (budgeted && cost > settings.slotBudget);
        };

        float scale = mThresholdScale;
        bool overBudget = false;
        uint32_t cost = 0;
        for (uint32_t step = 0; step <= kMaxBudgetBackoffSteps; ++step)
        {
            run(scale, selection, overBudget, cost);
            if (!overBudget || step == kMaxBudgetBackoffSteps)
                break;
            scale *= kBudgetBackoffFactor;
        }

        if (scale > 1.0f && !overBudget)
        {
            const float finerScale = std::max(scale / kBudgetBackoffFactor, 1.0f);
            GlobeTileSelection finer;
            bool finerOverBudget = false;
            uint32_t finerCost = 0;
            run(finerScale, finer, finerOverBudget, finerCost);

            const bool tilesFit = static_cast<float>(finer.tiles.size()) <= static_cast<float>(settings.maxVisibleTiles) * kBudgetReleaseFraction;
            const bool costFits = !budgeted || static_cast<float>(finerCost) <= static_cast<float>(settings.slotBudget) * kBudgetReleaseFraction;
            if (!finerOverBudget && tilesFit && costFits)
            {
                finer.cameraPosition = selection.cameraPosition;
                selection = std::move(finer);
                scale = finerScale;
            }
        }
        mThresholdScale = scale;
    }
}
