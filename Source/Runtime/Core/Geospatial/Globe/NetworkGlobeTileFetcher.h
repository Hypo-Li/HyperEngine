#pragma once
#include "GlobeTileAddressTemplate.h"
#include "GlobeTileFetcher.h"

#include <Core/Common/DerivedDataCache.h>
#include <Platform/HttpClient.h>

#include <atomic>
#include <cstdint>
#include <memory>

namespace hyp
{
    // 通过 HTTP 下载瓦片: 地址模板展开成 URL; 先查磁盘缓存(以 URL 的哈希为键, 放在可执行文件目录的 Caches/Tiles 下),
    // 命中就直接返回, 没命中才发请求, 请求成功后写入磁盘缓存。请求是异步的, 可以取消。
    class NetworkGlobeTileFetcher final : public IGlobeTileFetcher
    {
    public:
        explicit NetworkGlobeTileFetcher(GlobeTileAddressTemplate addressTemplate, HttpClient::Settings settings = {});

        ~NetworkGlobeTileFetcher() override;

        Handle fetch(const GlobeTileCoord& coord, Callback callback) override;

        void cancel(Handle handle) override;

        // 瓦片模板只指向单个主机, 所以取每主机连接数
        uint32_t getMaxConcurrency() const override;

    private:
        GlobeTileAddressTemplate mAddressTemplate;
        uint32_t mMaxConcurrency;
        DerivedDataCache mCache;
        std::atomic<uint32_t> mCacheHits{ 0 };
        std::atomic<uint32_t> mCacheMisses{ 0 };
        std::unique_ptr<HttpClient> mHttpClient;
    };
}
