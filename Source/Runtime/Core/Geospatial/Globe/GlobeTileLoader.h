#pragma once
#include "GlobeTileFetcher.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace hyp
{
    // 一个图层的后台加载器: 把"想要这些瓦片"变成"解码好的像素"。
    //
    // 数据流: 渲染线程调用 setWanted 给出按优先级排好的瓦片清单 → 4 个工作线程从队列里取瓦片, 通过 IGlobeTileFetcher 取回字节
    // (同时在途的请求数不超过 fetcher 的并发度) → 字节进入解码队列 → 工作线程解码成像素并跑 PixelConverter
    // → 结果进入完成队列 → 渲染线程每帧用 drainCompleted 取走。
    // 工作线程取任务时优先做解码, 其次才发起新的下载, 这样已经到手的数据尽快变成可用的像素。
    //
    // pending 集合记录"已经请求但结果还没被取走"的瓦片: 在它被 drainCompleted 取走之前不会重复请求。
    class GlobeTileLoader
    {
    public:
        struct Result
        {
            GlobeTileCoord coord;
            GlobeTileFetchResult::Status status = GlobeTileFetchResult::Status::Failed;
            // 仅 mip 0, 默认是 RGBA8, 设了 pixelConverter 时是它改写后的内容
            std::shared_ptr<const std::vector<uint8_t>> pixels;
        };

        // pixelConverter 在工作线程上对解码出的 RGBA8 原地改写, 可以改变像素数组的大小;
        // tileSize 为 0 时不缩放解码出的瓦片
        using PixelConverter = std::function<void(std::vector<uint8_t>&, uint32_t width, uint32_t height)>;

        // format 告诉解码器文件格式(如 "png"、"tif"); tileSize 是期望的瓦片边长, 边长不同的方形瓦片会被缩放到它, 非方形的判为无效
        GlobeTileLoader(
            std::shared_ptr<IGlobeTileFetcher> fetcher,
            std::string format,
            uint32_t tileSize,
            PixelConverter pixelConverter = nullptr
        );

        ~GlobeTileLoader();

        GlobeTileLoader(const GlobeTileLoader&) = delete;
        GlobeTileLoader& operator=(const GlobeTileLoader&) = delete;

        // wanted 按优先级从高到低; 不在其中的排队请求被丢弃, 在途请求只在需要腾出并发名额时才取消
        void setWanted(std::span<const GlobeTileCoord> wanted);

        // 取走最多 maxCount 个已经完成(成功或失败)的结果, 渲染线程每帧调用; 限制数量是为了控制每帧的上传量
        std::vector<Result> drainCompleted(size_t maxCount);

        // 已请求但结果尚未被 drainCompleted 取走的瓦片数
        uint32_t getPendingCount() const;

    private:
        // 已经下载完、等待解码的瓦片
        struct PendingDecode
        {
            GlobeTileCoord coord;
            std::vector<uint8_t> bytes;
        };

        // 正在下载的瓦片; handle 用于取消, 同步完成的 fetcher 返回无效句柄; startTime 用于统计耗时和决定先取消哪个
        struct InFlightRequest
        {
            IGlobeTileFetcher::Handle handle = IGlobeTileFetcher::kInvalidHandle;
            std::chrono::steady_clock::time_point startTime;
        };

        struct Stats
        {
            uint64_t downloaded = 0;
            uint64_t downloadedBytes = 0;
            double downloadMsTotal = 0.0;
            double downloadMsMax = 0.0;
            uint64_t downloadFailed = 0;
            uint64_t cancelled = 0;
            uint64_t decoded = 0;
            double decodeMsTotal = 0.0;
            double decodeMsMax = 0.0;
            uint32_t peakInFlight = 0;
        };

        void workerMain();

        void startFetch(const GlobeTileCoord& coord);

        void onFetched(const GlobeTileCoord& coord, GlobeTileFetchResult&& result);

        void decode(const GlobeTileCoord& coord, const std::vector<uint8_t>& bytes);

        void decodeTile(const GlobeTileCoord& coord, const std::vector<uint8_t>& bytes);

        void logStats() const;

        void complete(const GlobeTileCoord& coord, GlobeTileFetchResult::Status status, std::shared_ptr<const std::vector<uint8_t>> pixels);

        bool canStartFetch() const;

    private:
        std::shared_ptr<IGlobeTileFetcher> mFetcher;
        std::string mFormat;
        uint32_t mTileSize;
        PixelConverter mPixelConverter;
        uint32_t mMaxInFlight;

        // 以下队列都被 mMutex 保护: 渲染线程和 4 个工作线程以及 fetcher 的回调线程都会访问
        mutable std::mutex mMutex;
        std::condition_variable mCondition;
        // 等待下载的瓦片, 按优先级排好
        std::deque<GlobeTileCoord> mQueue;
        std::unordered_map<GlobeTileCoord, InFlightRequest, GlobeTileCoordHash> mInFlight;
        std::deque<PendingDecode> mDecodeQueue;
        // 已完成、等渲染线程取走的结果
        std::deque<Result> mCompleted;
        // 已请求但结果尚未被取走的瓦片(包括排队中、下载中、解码中、完成未取走)
        std::unordered_set<GlobeTileCoord, GlobeTileCoordHash> mPending;
        std::vector<std::thread> mWorkers;
        bool mStop = false;
        Stats mStats;
        std::chrono::steady_clock::time_point mStartTime = std::chrono::steady_clock::now();
    };
}
