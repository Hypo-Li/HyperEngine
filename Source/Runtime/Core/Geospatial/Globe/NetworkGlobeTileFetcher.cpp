#include "NetworkGlobeTileFetcher.h"

#include <Core/Common/Hash.h>
#include <Core/Common/LogSystem.h>
#include <Platform/Platform.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hyp
{
    namespace
    {
        // HTTP 状态码分类: 404 是瓦片不存在; 其他 4xx(除了 408 超时和 429 限流)是请求本身有问题, 重试没用; 其余(5xx 等)当作暂时失败
        GlobeTileFetchResult::Status classifyHttpFailure(int httpStatus)
        {
            if (httpStatus == 404)
                return GlobeTileFetchResult::Status::NotFound;
            if (httpStatus >= 400 && httpStatus < 500 && httpStatus != 408 && httpStatus != 429)
                return GlobeTileFetchResult::Status::Invalid;
            return GlobeTileFetchResult::Status::Failed;
        }

        GlobeTileFetchResult toFetchResult(const std::string& url, HttpResponse&& response)
        {
            GlobeTileFetchResult result;
            if (response.cancelled)
            {
                result.status = GlobeTileFetchResult::Status::Cancelled;
            }
            else if (response.status >= 200 && response.status < 300)
            {
                result.status = GlobeTileFetchResult::Status::Ok;
                result.bytes = std::move(response.body);
            }
            else
            {
                result.status = classifyHttpFailure(static_cast<int>(response.status));
                LOG_WARN("NetworkGlobeTileFetcher: {} failed with HTTP {} {}", url, response.status, response.error);
            }
            return result;
        }
    }

    NetworkGlobeTileFetcher::NetworkGlobeTileFetcher(GlobeTileAddressTemplate addressTemplate, HttpClient::Settings settings) :
        mAddressTemplate(std::move(addressTemplate)),
        mMaxConcurrency(settings.maxConnectionsPerHost),
        mCache(Platform::getExecutableDir() / "Caches", "Tiles")
    {
        if (settings.userAgent.empty())
            settings.userAgent = "HyperEngine/NetworkGlobeTileFetcher";
        mHttpClient = std::make_unique<HttpClient>(settings);
    }

    NetworkGlobeTileFetcher::~NetworkGlobeTileFetcher()
    {
        mHttpClient.reset();
        LOG_INFO("NetworkGlobeTileFetcher cache: {} hits, {} misses", mCacheHits.load(), mCacheMisses.load());
    }

    // 先查磁盘缓存(键是 URL 的 128 位哈希), 命中就同步回调; 否则异步发 HTTP 请求, 成功时顺便写进磁盘缓存再回调。
    // 返回的句柄可以用来取消请求。
    IGlobeTileFetcher::Handle NetworkGlobeTileFetcher::fetch(const GlobeTileCoord& coord, Callback callback)
    {
        HttpRequest request;
        request.url = mAddressTemplate.expand(coord);
        std::string url = request.url;
        const uint128_t key = Hash::compute(std::string_view(url), Hash::Algorithm128::xxHash);

        if (std::optional<std::vector<uint8_t>> cached = mCache.tryLoad(key); cached && !cached->empty())
        {
            ++mCacheHits;
            GlobeTileFetchResult result;
            result.status = GlobeTileFetchResult::Status::Ok;
            result.bytes = std::move(*cached);
            callback(std::move(result));
            return kInvalidHandle;
        }

        ++mCacheMisses;
        return mHttpClient->submit(
            std::move(request),
            [this, key, callback = std::move(callback), url = std::move(url)](HttpResponse&& response)
            {
                if (!response.cancelled && response.status >= 200 && response.status < 300)
                    mCache.save(key, response.body);
                callback(toFetchResult(url, std::move(response)));
            }
        );
    }

    void NetworkGlobeTileFetcher::cancel(Handle handle)
    {
        mHttpClient->cancel(handle);
    }

    uint32_t NetworkGlobeTileFetcher::getMaxConcurrency() const
    {
        return mMaxConcurrency;
    }
}
