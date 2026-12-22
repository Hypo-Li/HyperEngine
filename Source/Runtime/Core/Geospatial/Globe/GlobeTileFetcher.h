#pragma once
#include "GlobeTile.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace hyp
{
    // 取一块瓦片的结果: 状态 + 原始(未解码的)文件字节。上层缓存会按状态区别对待:
    // NotFound 和 Invalid 记为"这块瓦片不存在", 以后不再请求; Failed 进入指数退避, 稍后重试; Cancelled 当作什么都没发生。
    struct GlobeTileFetchResult
    {
        enum class Status : uint8_t
        {
            Ok,
            // 数据源里没有这块瓦片(文件不存在、HTTP 404)
            NotFound,
            // 暂时性失败(网络错误、服务器 5xx 等), 以后可能成功
            Failed,
            // 重试也不会成功
            Invalid,
            // 被上层取消(不再需要这块瓦片), 不算失败
            Cancelled,
        };

        Status status = Status::Failed;
        std::vector<uint8_t> bytes;
    };

    // 瓦片数据的获取接口: 给一个瓦片坐标, 取回它的文件字节。实现有 FileGlobeTileFetcher(本地文件)和 NetworkGlobeTileFetcher(HTTP)。
    // 它不负责解码, 也不关心瓦片的投影和格式, 这些由 GlobeTileLoader 处理。
    class IGlobeTileFetcher
    {
    public:
        using Handle = uint64_t;
        // 回调的调用线程不定
        using Callback = std::function<void(GlobeTileFetchResult&&)>;

        static constexpr Handle kInvalidHandle = 0;

        virtual ~IGlobeTileFetcher() = default;

        // 每次 fetch 的回调恰好调用一次, 包括被取消时
        virtual Handle fetch(const GlobeTileCoord& coord, Callback callback) = 0;

        virtual void cancel(Handle handle) = 0;

        // 同步完成的实现不受此限, 其并发度取决于调用线程数
        virtual uint32_t getMaxConcurrency() const = 0;
    };
}
