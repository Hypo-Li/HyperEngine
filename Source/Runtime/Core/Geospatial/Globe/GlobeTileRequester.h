#pragma once
#include "GlobeTile.h"
#include "GlobeTilePool.h"
#include "WebMercator.h"

#include <Core/Math/Vector.h>

#include <array>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace hyp
{
    // admit 的结果, plan 据此决定继续还是停止
    enum class GlobeTileRequestResult : uint8_t
    {
        Requested,
        // 瓦片或它的某个源瓦片不存在、在退避期或已驻留, 本帧不必请求
        Skipped,
        // 源池装不下这个目标的全部源瓦片, 后面优先级更低的目标也不应再准入
        PoolFull,
    };

    struct GlobeTileRequesterDesc
    {
        ImageryProjection projection = ImageryProjection::Geodetic;
        // 源数据集的最大级别, 不是地球瓦片的最大级别
        uint32_t sourceMaxLevel = 0;
        // 级别小于这个值的瓦片永不淘汰
        uint32_t pinnedLevelCount = 1;
    };

    // 一个图层的"向加载器要什么": 每帧把所有视图的需求去重、分档、排序, 得到"应该向加载器要哪些瓦片, 按什么顺序";
    // 同时记住哪些瓦片已知不存在、哪些下载失败过, 这些瓦片不会再被请求(失败的按次数退避后重试)。
    // 它自己不接收加载结果, 也不创建重投影任务, 加载结果由使用它的一方调用 recordLoaded / recordMissing / recordFailure 告知。
    //
    // 请求的单位: 经纬度数据请求的就是目标瓦片; 墨卡托数据请求的是目标瓦片所需的源瓦片, 目标瓦片要由它们重投影出来。
    // "不存在"和"失败"的记录都按请求的单位记。
    class GlobeTileRequester
    {
    public:
        // targets 是目标数组的槽位簿记; sources 只有墨卡托数据才有, 是源数组的槽位簿记。两者都由调用方持有, 必须比本对象活得久
        GlobeTileRequester(const GlobeTileRequesterDesc& desc, GlobeTilePool& targets, GlobeTilePool* sources);

        ImageryProjection getProjection() const noexcept
        {
            return mProjection;
        }

        // 地球瓦片的最大级别(墨卡托时比源数据集的最大级别少 1, 因为目标瓦片取源瓦片的下一级)
        uint32_t getMaxLevel() const noexcept
        {
            return mMaxLevel;
        }

        const std::vector<GlobeTileCoord>& getPinnedCoords() const noexcept
        {
            return mPinnedCoords;
        }

        // 数据源里没有被证明这块瓦片不存在。超过最大级别一定不存在; 经纬度数据只看这块瓦片自己是否被记为不存在;
        // 墨卡托数据要看它需要的全部源瓦片, 任何一块已知不存在就没法拼出这块目标瓦片(目标完全落在墨卡托的纬度范围之外也不存在)。
        bool mayExist(const GlobeTileCoord& coord) const;

        // 值得请求: 可能存在、还没驻留、不在失败后的退避期
        bool isRequestable(const GlobeTileCoord& coord) const;

        // 一个视图想画这块瓦片, 请把它的数据准备好; awaited 表示这块瓦片自己没有被画出来, 而是被它的后代替代。
        // viewKey 越小越靠近视野中心, 作为同一档次内的排序依据
        void addDemand(const GlobeTileCoord& tile, double viewKey, bool awaited);

        // 处理 addDemand 累积的需求, 得到要交给加载器的下载清单(按优先级从高到低)。每帧从头计算, 处理完清空需求
        void plan(std::vector<GlobeTileCoord>& wanted);

        // 已知不存在的瓦片集合每变化一次加 1, 用来判断选择结果是否还有效
        uint64_t getMissingVersion() const noexcept
        {
            return mMissingVersion;
        }

        // 是否有下载失败、还在等待重试的记录
        bool hasFailures() const noexcept
        {
            return !mFailures.empty();
        }

        // 加载器交回了这块请求单位的瓦片
        void recordLoaded(const GlobeTileCoord& coord);

        // 服务器 404 或内容无效: 永不再请求
        void recordMissing(const GlobeTileCoord& coord);

        // 可能是暂时的失败: 第 n 次失败后等 60 × 2^(n-1) 帧再重试, 上限 3600 帧
        void recordFailure(const GlobeTileCoord& coord);

        // 本帧已准入的墨卡托目标瓦片, 用来创建重投影任务
        const std::vector<GlobeTileCoord>& getAdmitted() const noexcept
        {
            return mAdmitted;
        }

        // 清空本帧的准入记录
        void endFrame();

        // 一块瓦片的"视野优先级": 瓦片中心到相机的距离, 再乘以 (1 - cosθ), θ 是瓦片中心方向与相机朝向的夹角。
        // 正对相机的瓦片 θ = 0, 键值为 0, 最优先; 越偏离视线、越远键值越大。cameraDirection 为空时只用距离。
        // cameraPosition 和 cameraDirection 都在地球的局部空间里
        static double computeViewKey(const GlobeTileCoord& tile, const double3& cameraPosition, const float3* cameraDirection);

    private:
        struct Demand
        {
            GlobeTileCoord tile;
            double viewKey;
            bool awaited;
        };

        // 档次从小到大优先级从高到低:
        //   Pinned: 永不淘汰的低级别瓦片(整个地球的底图), 必须最先到位;
        //   Fill:   画面上正在用更粗的祖先数据顶着, 需要补上更细的数据;
        //   Retain: 自己已经有数据, 只是要把它的父瓦片留作缩小时的后备, 最不急。
        enum class Tier : uint32_t
        {
            Pinned,
            Fill,
            Retain,
        };

        // 去重后的候选请求: 同一块瓦片可能被多个视图、多种理由提出, 只保留最优的那条(见 isBetter)
        struct Candidate
        {
            GlobeTileCoord tile;
            Tier tier;
            // 现在画着的数据比想要的粗了几级; 越大说明画面越糊、越急
            uint32_t levelDelta;
            double viewKey;
        };

        // 下载失败(网络错误等, 可能重试成功)的记录: 失败次数越多, 下次允许重试的帧号越晚(指数退避)
        struct FailureRecord
        {
            uint32_t count = 0;
            uint64_t retryAtFrame = 0;
        };

        static bool isBetter(const Candidate& a, const Candidate& b);

        void offer(const GlobeTileCoord& tile, Tier tier, uint32_t levelDelta, double viewKey);

        bool isBackingOff(const GlobeTileCoord& coord) const;

        // 墨卡托目标瓦片所需的源瓦片范围; 只取决于坐标, 所以缓存起来。目标落在墨卡托纬度范围之外时返回 false
        bool getMercatorSources(const GlobeTileCoord& target, MercatorSources& sources) const;

        // 按优先级逐个调用: "这块瓦片我要, 能收吗?" 收得下就把需要下载的瓦片追加进 requests。
        //   经纬度数据: 目标瓦片本身就是要下载的, 已驻留/不存在/退避中就返回 Skipped。
        //   墨卡托数据: 目标瓦片要由若干行源瓦片拼成, 要下载的是这些源瓦片。逐行检查:
        //     - 已驻留的源瓦片: 本帧要用到它, 但它当前可能不受保护, 需要先把它保护起来(toProtect 计数);
        //     - 已知不存在或退避中的源瓦片: 这块目标整个放弃;
        //     - 缺失且本帧还没有计划的: 记为缺失, 需要请求。
        //   然后核算源池容量: 受保护的槽位数 + 要新保护的 + 本帧已计划的 + 本次缺失的, 超过源池大小就返回 PoolFull,
        //   让 plan 停止(优先级更低的目标不应抢占这个池子); 容量够就把已驻留的源瓦片标为本帧在用, 登记缺失的源瓦片, 并把目标记入 mAdmitted。
        GlobeTileRequestResult admit(const GlobeTileCoord& target, std::vector<GlobeTileCoord>& requests);

    private:
        ImageryProjection mProjection;
        uint32_t mMaxLevel;
        GlobeTilePool& mTargets;
        GlobeTilePool* mSources;

        // 已被证明不存在(服务器 404 或内容无效)的瓦片, 永不再请求
        std::unordered_set<GlobeTileCoord, GlobeTileCoordHash> mMissing;
        uint64_t mMissingVersion = 0;
        std::unordered_map<GlobeTileCoord, FailureRecord, GlobeTileCoordHash> mFailures;

        struct CachedSources
        {
            bool valid;
            MercatorSources sources;
        };
        mutable std::unordered_map<GlobeTileCoord, CachedSources, GlobeTileCoordHash> mSourcesCache;
        // 需要永不淘汰的瓦片(级别小于 pinnedLevelCount 且可能存在), 构造时一次算好
        std::vector<GlobeTileCoord> mPinnedCoords;

        std::vector<Demand> mDemands;
        std::unordered_map<GlobeTileCoord, Candidate, GlobeTileCoordHash> mBest;
        std::vector<Candidate> mSorted;

        // 本帧已准入的墨卡托目标瓦片; endFrame 清空
        std::vector<GlobeTileCoord> mAdmitted;
        // 本帧已经计划下载的源瓦片, 避免多个目标瓦片重复请求同一块源瓦片; endFrame 清空
        std::unordered_set<GlobeTileCoord, GlobeTileCoordHash> mPlannedSources;
    };
}
