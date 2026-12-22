#pragma once
#include "GlobeTile.h"

#include <Core/Math/Frustum.h>
#include <Core/Math/Matrix.h>
#include <Core/Math/Sphere.h>
#include <Core/Math/Vector.h>

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace hyp
{
    using GlobeTileCoordSet = std::unordered_set<GlobeTileCoord, GlobeTileCoordHash>;

    struct GlobeTileSelectorSettings
    {
        // 一个纹素投到屏幕上超过这么多像素就继续细分; 越小画面越清晰、瓦片越多
        float maxScreenSpaceError = 2.0f;
        // 最深细分到第几级
        uint32_t maxLevel = 17;
        // 一帧最多选多少块瓦片; 超过时选择器会自动放宽屏幕误差来压低数量
        uint32_t maxVisibleTiles = 192;
        // 一块瓦片的纹理边长(像素), 用来估算纹素在世界里有多大
        uint32_t tileResolution = 256;
        // 地形可能比椭球面高出多少米; 剔除时瓦片的包围球要加上它
        float elevationMargin = 0.0f;
        // 为 0 时不按槽位成本限制; 成本里的钉住瓦片已从这个预算中扣除
        uint32_t slotBudget = 0;

        bool operator==(const GlobeTileSelectorSettings&) const = default;
    };

    // 选择所需的相机信息; 位置在世界空间, 选择器内部会换算到地球的局部空间
    struct GlobeTileSelectionView
    {
        double3 cameraPosition;
        CullingFrustum frustum;
        // 视口高度(像素)和投影矩阵的纵向缩放, 两者相乘再乘 0.5 就是"距离 1 米处 1 米对应多少像素"
        double viewportHeight = 0.0;
        double projectionScaleY = 0.0;
        bool perspective = true;
    };

    // 数据层(影像缓存)对一块瓦片的数据情况; 默认值表示"没有任何数据层信息"
    struct GlobeTileAvailability
    {
        // 这块瓦片在数据源里有没有可能存在(没被证明不存在); 不存在的瓦片不值得再往下细分
        bool mayExist = true;
        // 这块瓦片自己的数据是否已经在 GPU 里
        bool resident = false;
        // 它的某个后代的数据是否已经在 GPU 里(比如它的数据还没下载完, 但子瓦片已经有了); 自己已驻留时不计算, 为 false
        bool hasResidentDescendant = false;
        // 一个纹素的实际尺寸相对"按级别推算的尺寸"的缩放; 墨卡托数据在高纬度被拉伸, 这里是 cos(纬度)
        double texelScale = 1.0;
    };

    // 选择器向数据层询问一块瓦片的数据情况。用回调是为了让选择器不依赖缓存类; 不提供时选择器不考虑数据, 只按几何误差细分
    using GlobeTileAvailabilityQuery = std::function<GlobeTileAvailability(const GlobeTileCoord&)>;

    struct GlobeTileSelection
    {
        // 本帧要画的瓦片, 互不重叠, 合起来恰好覆盖可见的地表
        std::vector<GlobeTileCoord> tiles;
        // 按几何误差本该画、但自己的数据没到所以被后代顶替的瓦片; 为它们请求数据, 到了之后可以用一块换掉若干块
        std::vector<GlobeTileCoord> awaitedTiles;
        // 选中 ∪ 被等待 ∪ 选中瓦片的父瓦片, 只在 slotBudget 不为 0 时填充
        std::vector<GlobeTileCoord> occupiedTiles;
        // 相机在地球局部空间里的位置, 调用方算请求优先级时要用
        double3 cameraPosition;
    };

    // 从第 0 级的两块根瓦片开始递归遍历四叉树, 决定本帧画哪些瓦片:
    //   1. 剔除: 瓦片的包围球不在视锥内、或在地平线以下(被地球自己挡住)的整棵子树都不要;
    //   2. 细分: 一个纹素投到屏幕上的像素数超过 maxScreenSpaceError, 且至少有一个子瓦片可能存在, 就换成四个子瓦片;
    //   3. 顶替: 要画的瓦片自己的数据没到、但已有后代的数据时, 改画那些后代, 并记入 awaitedTiles;
    //   4. 预算: 瓦片数超过 maxVisibleTiles 或槽位成本超过 slotBudget 时, 把屏幕误差阈值乘以 1.25 重选(最多 10 次),
    //      压力缓解后再尝试一点点放回去。阈值系数保存在 mThresholdScale 里跨帧延续, 所以每个视图要有自己的选择器。
    class GlobeTileSelector
    {
    public:
        // worldMatrix 只含平移、旋转和等比缩放, availability 为空时不考虑数据;
        // occupied 是同一帧里其他视图已经占用的瓦片, 与本次的成本合并后不得超过 slotBudget
        void select(
            const GlobeTileSelectionView& view,
            const GlobeTileSelectorSettings& settings,
            const double4x4& worldMatrix,
            const GlobeTileAvailabilityQuery* availability,
            const GlobeTileCoordSet* occupied,
            GlobeTileSelection& selection
        );

    private:
        // 一次遍历用到的全部参数; 预算退避需要用不同阈值重复遍历, 每次都拷贝一份, 互不影响
        struct Context
        {
            double4x4 localToWorld;
            double scale;
            double3 cameraPosition;
            const CullingFrustum* frustum;
            const GlobeTileAvailabilityQuery* availability;
            double pixelsPerMeterAtUnitDistance;
            bool perspective;
            bool horizonEnabled;
            double horizonAngle;
            double elevationMargin;
            float maxScreenSpaceError;
            uint32_t maxLevel;
            uint32_t maxTiles;
            double tileResolution;
            bool truncated;
        };

        // 瓦片在地球局部空间里的包围球, 按 GlobeTileCoord 缓存在 mBounds 里
        Sphered getBound(const GlobeTileCoord& key);

        bool isCulled(const Context& context, const Sphered& bound) const;

        static bool mayExist(const Context& context, const GlobeTileCoord& key);

        static bool anyChildMayExist(const Context& context, const GlobeTileCoord& key);

        void emitSubstitute(Context& context, const GlobeTileCoord& key, GlobeTileSelection& selection);

        void traverse(Context& context, const GlobeTileCoord& key, GlobeTileSelection& selection);

        void selectOnce(Context& context, float thresholdScale, GlobeTileSelection& selection);

        static uint32_t measureCost(const GlobeTileCoordSet* occupied, GlobeTileSelection& selection, bool fillCostTiles);

        std::unordered_map<GlobeTileCoord, Sphered, GlobeTileCoordHash> mBounds;
        float mThresholdScale = 1.0f;
    };
}
