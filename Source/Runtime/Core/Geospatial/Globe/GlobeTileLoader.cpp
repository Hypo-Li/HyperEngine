#include "GlobeTileLoader.h"

#include <Core/Common/LogSystem.h>
#include <Core/Plugin/ImageDecoding.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace hyp
{
    namespace
    {
        // 工作线程数: 同时负责发起下载和解码
        constexpr uint32_t kWorkerCount = 4;

        // 把解码出的 1 到 4 通道 8 位图统一转成 RGBA8(灰度复制到 RGB, 缺 alpha 补 255); 其他格式不支持, 返回空
        std::shared_ptr<std::vector<uint8_t>> convertToRgba8(const DecodedImage& image)
        {
            size_t channels;
            switch (image.info.format)
            {
            case ImageFormat::R8_UNORM:
                channels = 1;
                break;
            case ImageFormat::RG8_UNORM:
                channels = 2;
                break;
            case ImageFormat::RGB8_UNORM:
                channels = 3;
                break;
            case ImageFormat::RGBA8_UNORM:
                channels = 4;
                break;
            default:
                return nullptr;
            }

            const size_t pixelCount = static_cast<size_t>(image.info.width) * image.info.height;
            auto rgba = std::make_shared<std::vector<uint8_t>>(pixelCount * 4);
            const uint8_t* src = image.pixels.data();
            uint8_t* dst = rgba->data();
            for (size_t i = 0; i < pixelCount; ++i, src += channels, dst += 4)
            {
                switch (channels)
                {
                case 1:
                    dst[0] = dst[1] = dst[2] = src[0];
                    dst[3] = 255;
                    break;
                case 2:
                    dst[0] = dst[1] = dst[2] = src[0];
                    dst[3] = src[1];
                    break;
                case 3:
                    dst[0] = src[0];
                    dst[1] = src[1];
                    dst[2] = src[2];
                    dst[3] = 255;
                    break;
                default:
                    std::memcpy(dst, src, 4);
                    break;
                }
            }
            return rgba;
        }

        // 源比目标大时按面积加权取平均, 比目标小时做双线性
        std::vector<uint8_t> resizeRgba8(const std::vector<uint8_t>& source, uint32_t sourceSize, uint32_t targetSize)
        {
            std::vector<uint8_t> target(static_cast<size_t>(targetSize) * targetSize * 4);
            const double scale = static_cast<double>(sourceSize) / targetSize;
            const auto sourcePixel = [&](uint32_t x, uint32_t y, uint32_t channel)
            {
                return static_cast<double>(source[(static_cast<size_t>(y) * sourceSize + x) * 4 + channel]);
            };

            for (uint32_t ty = 0; ty < targetSize; ++ty)
            {
                for (uint32_t tx = 0; tx < targetSize; ++tx)
                {
                    double sum[4] = {};
                    if (scale > 1.0)
                    {
                        const double x0 = tx * scale;
                        const double x1 = x0 + scale;
                        const double y0 = ty * scale;
                        const double y1 = y0 + scale;
                        double totalWeight = 0.0;
                        for (uint32_t sy = static_cast<uint32_t>(y0); sy < sourceSize && sy < y1; ++sy)
                        {
                            const double weightY = std::min(y1, sy + 1.0) - std::max(y0, static_cast<double>(sy));
                            for (uint32_t sx = static_cast<uint32_t>(x0); sx < sourceSize && sx < x1; ++sx)
                            {
                                const double weight = weightY * (std::min(x1, sx + 1.0) - std::max(x0, static_cast<double>(sx)));
                                totalWeight += weight;
                                for (uint32_t channel = 0; channel < 4; ++channel)
                                    sum[channel] += sourcePixel(sx, sy, channel) * weight;
                            }
                        }
                        for (double& value : sum)
                            value /= totalWeight;
                    }
                    else
                    {
                        const double maxIndex = sourceSize - 1.0;
                        const double fx = std::clamp((tx + 0.5) * scale - 0.5, 0.0, maxIndex);
                        const double fy = std::clamp((ty + 0.5) * scale - 0.5, 0.0, maxIndex);
                        const uint32_t x0 = static_cast<uint32_t>(fx);
                        const uint32_t y0 = static_cast<uint32_t>(fy);
                        const uint32_t x1 = std::min(x0 + 1, sourceSize - 1);
                        const uint32_t y1 = std::min(y0 + 1, sourceSize - 1);
                        const double ax = fx - x0;
                        const double ay = fy - y0;
                        for (uint32_t channel = 0; channel < 4; ++channel)
                        {
                            const double top = sourcePixel(x0, y0, channel) * (1.0 - ax) + sourcePixel(x1, y0, channel) * ax;
                            const double bottom = sourcePixel(x0, y1, channel) * (1.0 - ax) + sourcePixel(x1, y1, channel) * ax;
                            sum[channel] = top * (1.0 - ay) + bottom * ay;
                        }
                    }

                    uint8_t* out = target.data() + (static_cast<size_t>(ty) * targetSize + tx) * 4;
                    for (uint32_t channel = 0; channel < 4; ++channel)
                        out[channel] = static_cast<uint8_t>(std::clamp(sum[channel] + 0.5, 0.0, 255.0));
                }
            }
            return target;
        }
    }

    GlobeTileLoader::GlobeTileLoader(
        std::shared_ptr<IGlobeTileFetcher> fetcher,
        std::string format,
        uint32_t tileSize,
        PixelConverter pixelConverter) :
        mFetcher(std::move(fetcher)),
        mFormat(std::move(format)),
        mTileSize(tileSize),
        mPixelConverter(std::move(pixelConverter)),
        mMaxInFlight(mFetcher->getMaxConcurrency())
    {
        mWorkers.reserve(kWorkerCount);
        for (uint32_t i = 0; i < kWorkerCount; ++i)
            mWorkers.emplace_back([this] { workerMain(); });
    }

    GlobeTileLoader::~GlobeTileLoader()
    {
        {
            std::lock_guard lock(mMutex);
            mStop = true;
        }
        mCondition.notify_all();
        for (std::thread& worker : mWorkers)
            worker.join();

        std::vector<IGlobeTileFetcher::Handle> handles;
        {
            std::lock_guard lock(mMutex);
            handles.reserve(mInFlight.size());
            for (const auto& [coord, request] : mInFlight)
                handles.push_back(request.handle);
        }
        for (const IGlobeTileFetcher::Handle handle : handles)
            mFetcher->cancel(handle);

        {
            std::unique_lock lock(mMutex);
            mCondition.wait(lock, [this] { return mInFlight.empty(); });
        }
        logStats();
    }

    void GlobeTileLoader::logStats() const
    {
        Stats stats;
        {
            std::lock_guard lock(mMutex);
            stats = mStats;
        }

        const double lifetimeSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - mStartTime).count();
        const double averageDownloadMs = stats.downloaded ? stats.downloadMsTotal / static_cast<double>(stats.downloaded) : 0.0;
        const double averageDecodeMs = stats.decoded ? stats.decodeMsTotal / static_cast<double>(stats.decoded) : 0.0;
        LOG_INFO(
            "GlobeTileLoader stats over {:.1f}s: downloaded {} tiles ({:.2f} MB, avg {:.1f} ms, max {:.1f} ms), failed {}, cancelled {}, "
            "decoded {} tiles (avg {:.2f} ms, max {:.2f} ms), peak in-flight {}",
            lifetimeSeconds,
            stats.downloaded, static_cast<double>(stats.downloadedBytes) / (1024.0 * 1024.0), averageDownloadMs, stats.downloadMsMax,
            stats.downloadFailed, stats.cancelled,
            stats.decoded, averageDecodeMs, stats.decodeMsMax,
            stats.peakInFlight
        );
    }

    // 每帧用新的优先级清单整个替换排队中的请求:
    //   ① 先丢掉所有还没开始下载的排队请求(它们可能已经不重要了), 再把清单里"还没在 pending 里"的瓦片按顺序重新入队
    //      (已经在下载、解码或等待取走的不会重复入队);
    //   ② 如果入队的请求多于可用的并发名额, 就取消一部分在途的请求腾出名额, 只取消不在新清单里的, 并且先取消最晚开始的(进度最少);
    //   ③ 清单里的在途请求永远不会被取消。
    void GlobeTileLoader::setWanted(std::span<const GlobeTileCoord> wanted)
    {
        std::vector<IGlobeTileFetcher::Handle> cancels;
        {
            std::lock_guard lock(mMutex);
            for (const GlobeTileCoord& queued : mQueue)
                mPending.erase(queued);
            mQueue.clear();

            for (const GlobeTileCoord& coord : wanted)
            {
                if (mPending.insert(coord).second)
                    mQueue.push_back(coord);
            }

            const size_t freeSlots = mMaxInFlight > mInFlight.size() ? mMaxInFlight - mInFlight.size() : 0;
            if (mQueue.size() > freeSlots)
            {
                const std::unordered_set<GlobeTileCoord, GlobeTileCoordHash> wantedSet(wanted.begin(), wanted.end());
                std::vector<std::pair<std::chrono::steady_clock::time_point, IGlobeTileFetcher::Handle>> unwanted;
                for (const auto& [coord, request] : mInFlight)
                {
                    if (request.handle != IGlobeTileFetcher::kInvalidHandle && !wantedSet.contains(coord))
                        unwanted.emplace_back(request.startTime, request.handle);
                }

                // 最晚开始的进度最少, 先取消
                std::sort(unwanted.begin(), unwanted.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                const size_t cancelCount = std::min(mQueue.size() - freeSlots, unwanted.size());
                for (size_t i = 0; i < cancelCount; ++i)
                    cancels.push_back(unwanted[i].second);
            }
        }

        for (const IGlobeTileFetcher::Handle handle : cancels)
            mFetcher->cancel(handle);
        mCondition.notify_all();
    }

    std::vector<GlobeTileLoader::Result> GlobeTileLoader::drainCompleted(size_t maxCount)
    {
        std::vector<Result> drained;
        std::lock_guard lock(mMutex);
        while (!mCompleted.empty() && drained.size() < maxCount)
        {
            mPending.erase(mCompleted.front().coord);
            drained.push_back(std::move(mCompleted.front()));
            mCompleted.pop_front();
        }
        return drained;
    }

    uint32_t GlobeTileLoader::getPendingCount() const
    {
        std::lock_guard lock(mMutex);
        return static_cast<uint32_t>(mPending.size());
    }

    bool GlobeTileLoader::canStartFetch() const
    {
        return !mQueue.empty() && mInFlight.size() < mMaxInFlight;
    }

    // 工作线程的主循环: 醒来后先看有没有待解码的字节(有就解码), 没有再看能不能发起新的下载
    // (队列非空且在途请求数未达上限)。取到任务后在锁外执行, 避免阻塞其他线程。
    void GlobeTileLoader::workerMain()
    {
        while (true)
        {
            bool isDecode = false;
            GlobeTileCoord coord;
            std::vector<uint8_t> bytes;
            {
                std::unique_lock lock(mMutex);
                mCondition.wait(lock, [this] { return mStop || !mDecodeQueue.empty() || canStartFetch(); });
                if (mStop)
                    return;

                if (!mDecodeQueue.empty())
                {
                    isDecode = true;
                    coord = mDecodeQueue.front().coord;
                    bytes = std::move(mDecodeQueue.front().bytes);
                    mDecodeQueue.pop_front();
                }
                else
                {
                    coord = mQueue.front();
                    mQueue.pop_front();
                    mInFlight.emplace(coord, InFlightRequest{ IGlobeTileFetcher::kInvalidHandle, std::chrono::steady_clock::now() });
                    mStats.peakInFlight = std::max(mStats.peakInFlight, static_cast<uint32_t>(mInFlight.size()));
                }
            }

            if (isDecode)
                decode(coord, bytes);
            else
                startFetch(coord);
        }
    }

    // 向 fetcher 发起一次下载。同步完成的 fetcher(如读文件)会在 fetch 返回前就调用回调, 所以句柄在回调之后才回填;
    // 回调发生得早时 mInFlight 里已经没有这条记录, 回填就什么也不做。
    void GlobeTileLoader::startFetch(const GlobeTileCoord& coord)
    {
        const IGlobeTileFetcher::Handle handle = mFetcher->fetch(
            coord,
            [this, coord](GlobeTileFetchResult&& result) { onFetched(coord, std::move(result)); }
        );

        std::lock_guard lock(mMutex);
        const auto it = mInFlight.find(coord);
        if (it != mInFlight.end())
            it->second.handle = handle;
    }

    // fetcher 的回调(调用线程不定): 把这条从在途里移除, 然后按结果分流:
    //   成功 → 字节放进解码队列; 被取消 → 从 pending 里去掉就当没发生过; 其他(不存在、无效、失败) → 直接作为完成结果交回上层。
    void GlobeTileLoader::onFetched(const GlobeTileCoord& coord, GlobeTileFetchResult&& result)
    {
        std::lock_guard lock(mMutex);
        double elapsedMs = 0.0;
        const auto it = mInFlight.find(coord);
        if (it != mInFlight.end())
        {
            elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - it->second.startTime).count();
            mInFlight.erase(it);
        }

        switch (result.status)
        {
        case GlobeTileFetchResult::Status::Ok:
            ++mStats.downloaded;
            mStats.downloadedBytes += result.bytes.size();
            mStats.downloadMsTotal += elapsedMs;
            mStats.downloadMsMax = std::max(mStats.downloadMsMax, elapsedMs);
            mDecodeQueue.push_back(PendingDecode{ coord, std::move(result.bytes) });
            break;
        case GlobeTileFetchResult::Status::Cancelled:
            ++mStats.cancelled;
            mPending.erase(coord);
            break;
        default:
            ++mStats.downloadFailed;
            mCompleted.push_back(Result{ coord, result.status, nullptr });
            break;
        }
        mCondition.notify_all();
    }

    void GlobeTileLoader::decode(const GlobeTileCoord& coord, const std::vector<uint8_t>& bytes)
    {
        const auto begin = std::chrono::steady_clock::now();
        decodeTile(coord, bytes);
        const double elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();

        std::lock_guard lock(mMutex);
        ++mStats.decoded;
        mStats.decodeMsTotal += elapsedMs;
        mStats.decodeMsMax = std::max(mStats.decodeMsMax, elapsedMs);
    }

    // 解码一块瓦片并产出像素:
    //   ① 按 format 调插件解码(PNG、JPEG、TIFF 等), 失败 → 无效;
    //   ② 检查是否是普通的单层二维图, 以及 tileSize 不为 0 时图是否为方形, 不符 → 无效;
    //   ③ 转成 RGBA8; 唯一的例外是 float 单通道的图(高程 DEM)配了像素变换时, 原样保留浮点数据;
    //      tileSize 不为 0 且边长不等于它时, 把 RGBA8 缩放到 tileSize;
    //   ④ 跑 PixelConverter(影像不需要; 高程用它把像素解码成米、修复拼缝、重采样成 64×64);
    //   ⑤ 作为成功结果放入完成队列。任何一步失败都返回 Invalid, 上层会把这块瓦片记为"不存在"。
    void GlobeTileLoader::decodeTile(const GlobeTileCoord& coord, const std::vector<uint8_t>& bytes)
    {
        DecodedImage image;
        if (!decodeImage(bytes, image, mFormat))
        {
            LOG_WARN("GlobeTileLoader: failed to decode tile {}/{}/{} as '{}' ({} bytes)", coord.level, coord.x, coord.y, mFormat, bytes.size());
            complete(coord, GlobeTileFetchResult::Status::Invalid, nullptr);
            return;
        }

        const bool notSquare = mTileSize != 0 && image.info.width != image.info.height;
        if (notSquare
            || image.info.depth != 1 || image.info.mipCount != 1 || image.info.layerCount != 1 || image.info.faceCount != 1)
        {
            LOG_WARN("GlobeTileLoader: tile {}/{}/{} is {}x{}, expected a single square 2D image", coord.level, coord.x, coord.y, image.info.width, image.info.height);
            complete(coord, GlobeTileFetchResult::Status::Invalid, nullptr);
            return;
        }

        // R32_SFLOAT 不转 RGBA8, 原样交给 pixelConverter 按浮点解释
        const bool passthroughFloat = image.info.format == ImageFormat::R32_SFLOAT && mPixelConverter;
        std::shared_ptr<std::vector<uint8_t>> pixels = passthroughFloat
            ? std::make_shared<std::vector<uint8_t>>(std::move(image.pixels))
            : convertToRgba8(image);
        if (!pixels)
        {
            LOG_WARN("GlobeTileLoader: tile {}/{}/{} has unsupported pixel format {}", coord.level, coord.x, coord.y, static_cast<int>(image.info.format));
            complete(coord, GlobeTileFetchResult::Status::Invalid, nullptr);
            return;
        }
        uint32_t width = image.info.width;
        uint32_t height = image.info.height;
        if (!passthroughFloat && mTileSize != 0 && width != mTileSize)
        {
            pixels = std::make_shared<std::vector<uint8_t>>(resizeRgba8(*pixels, width, mTileSize));
            width = height = mTileSize;
        }
        if (mPixelConverter)
            mPixelConverter(*pixels, width, height);
        complete(coord, GlobeTileFetchResult::Status::Ok, std::move(pixels));
    }

    void GlobeTileLoader::complete(const GlobeTileCoord& coord, GlobeTileFetchResult::Status status, std::shared_ptr<const std::vector<uint8_t>> pixels)
    {
        std::lock_guard lock(mMutex);
        mCompleted.push_back(Result{ coord, status, std::move(pixels) });
    }
}
