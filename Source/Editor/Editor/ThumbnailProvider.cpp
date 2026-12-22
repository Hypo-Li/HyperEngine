#include "ThumbnailProvider.h"
#include "TextureThumbnailGenerator.h"
#include "MeshThumbnailGenerator.h"
#include "MaterialThumbnailGenerator.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Common/Hash.h>
#include <Core/Math/Math.h>
#include <Engine/Config.h>
#include <Engine/Context.h>

#include <RenderBase/FrameContext.h>
#include <RenderBase/Proxy/ProxyManager.h>
#include <RenderBase/RenderFrontend.h>
#include <RenderBase/Proxy/TextureProxy.h>

#include <TextureUtility/Mipmap.h>

#include <Platform/Platform.h>

#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace hyp::ed
{
    namespace
    {
        constexpr int kMaxNewRequestsPerFrame = 1;
        constexpr size_t kMaxPendingThumbnails = 16;

        constexpr uint32_t log2Floor(uint32_t v) { uint32_t r = 0; while (v >>= 1) ++r; return r; }
        constexpr uint32_t kThumbnailMipLevels = log2Floor(kThumbnailSize) + 1;
        // ImGui 后端的 Vulkan 描述符池现在是 1024(见 ImGuiBackend.cpp), 这里留出一半余量
        // 给 SceneView 视口/TextureEditor 预览这些别的 ImGui 纹理注册。
        constexpr size_t kMaxGpuThumbnails = 512;

        // GPU 端常驻的缩略图/图标纹理都不是资产, 不需要 Texture2D 那套压缩存储/离线烘焙语义——
        // 直接用 TextureUtility 生成 mip 链用的同一套 invokeGenerate(线性空间 box filter、
        // sRGB 感知)在这里现算, 只产出 mip1 及以后的字节(mip0 就是传进来的 mip0Rgba8, 调用方
        // 已经有了)。IsSRGB 由调用方按内容决定: 缩略图固定按 sRGB 编码(见 encodeLinearToRGBA8()
        // 的注释), 图标(loadIconTexture())保留 stb_image 读出来的"直接显示"字节, 传 false。
        template <bool IsSRGB>
        std::vector<uint8_t> generateThumbnailMipChain(std::span<const uint8_t> mip0Rgba8, uint32_t width, uint32_t height, uint32_t mipLevels)
        {
            if (mipLevels <= 1)
                return {};

            size_t chainSize = 0;
            {
                uint32_t mipWidth = width, mipHeight = height;
                for (uint32_t i = 1; i < mipLevels; ++i)
                {
                    mipWidth = std::max(mipWidth >> 1, 1u);
                    mipHeight = std::max(mipHeight >> 1, 1u);
                    chainSize += static_cast<size_t>(mipWidth) * mipHeight * 4;
                }
            }

            std::vector<uint8_t> mipChain(chainSize);
            invokeGenerate<PixelFormat::RGBA8_UNORM, IsSRGB>(
                width, height, 1,
                mip0Rgba8, std::span<uint8_t>(mipChain.data(), mipChain.size()),
                mipLevels - 1, MipmapFilter::Box
            );
            return mipChain;
        }
    }

    ThumbnailProvider::ThumbnailProvider() :
        mThumbnailDiskCache(Platform::getExecutableDir() / "Caches", "Thumbnails")
    {
        const std::filesystem::path& resourceDir = Context::get().getConfig().getResourceDir();
        loadIconTexture(resourceDir / "folder.png", mFolderIconHandle, mFolderIconProxyHandle);
        loadIconTexture(resourceDir / "asset.png", mAssetIconHandle, mAssetIconProxyHandle);
        mGenerators.push_back(std::make_unique<TextureThumbnailGenerator>());
        mGenerators.push_back(std::make_unique<MeshThumbnailGenerator>());
        mGenerators.push_back(std::make_unique<MaterialThumbnailGenerator>());
        mWorker = std::thread([this] { workerMain(); });
    }

    ThumbnailProvider::~ThumbnailProvider()
    {
        shutdown();
    }

    void ThumbnailProvider::loadIconTexture(const std::filesystem::path& pngPath, ImGuiTextureHandle& outHandle, TextureProxyHandle& outProxyHandle)
    {
        int width = 0, height = 0, channels = 0;
        stbi_uc* pixels = stbi_load(pngPath.string().c_str(), &width, &height, &channels, STBI_rgb_alpha);
        if (!pixels)
            return;

        size_t pixelDataSize = static_cast<size_t>(width) * height * 4;
        std::vector<uint8_t> mip0Rgba8(pixels, pixels + pixelDataSize);
        stbi_image_free(pixels);

        // 直接建 TextureProxy, 不经过 Texture2D——理由同 uploadThumbnail(): 这两张图标只
        // 上传一次、常驻显示, 不需要 Texture2D 为"可编辑资产"提供的那套压缩存储 source
        // pixels/DDC 缓存语义。
        //
        // isSRGB 必须是 false: 这里画的时候统一走原始 drawList->AddImage(), 不经过
        // SRGBImage() 那套会在采样后把硬件自动解码出的线性值重新编码回 sRGB 的自定义
        // pipeline(见 ImGuiShadedImage.h 的说明)——纹理标成 isSRGB=true 会让 GPU 采样时
        // 自动做一次 sRGB->线性解码, 但没有任何环节把它编回去, 显示出来的就是没做 gamma
        // 校正的线性值, 看起来发灰发平。stb_image 读出来的 PNG 字节本来就是"直接显示"
        // 语义, 不需要 GPU 再解码一次, mip 链生成同理要按 IsSRGB=false 解码/编码。
        uint32_t texWidth = static_cast<uint32_t>(width);
        uint32_t texHeight = static_cast<uint32_t>(height);
        uint32_t mipLevels = log2Floor(std::max(texWidth, texHeight)) + 1;
        std::vector<uint8_t> extraMips = generateThumbnailMipChain<false>(mip0Rgba8, texWidth, texHeight, mipLevels);

        struct UploadMip
        {
            uint32_t level;
            std::vector<uint8_t> data;
        };
        std::vector<UploadMip> uploadMips;
        uploadMips.reserve(mipLevels);
        uploadMips.push_back(UploadMip{ 0, std::move(mip0Rgba8) });
        {
            uint32_t mipWidth = texWidth, mipHeight = texHeight;
            size_t offset = 0;
            for (uint32_t level = 1; level < mipLevels; ++level)
            {
                mipWidth = std::max(mipWidth >> 1, 1u);
                mipHeight = std::max(mipHeight >> 1, 1u);
                size_t levelSize = static_cast<size_t>(mipWidth) * mipHeight * 4;
                uploadMips.push_back(UploadMip{ level, std::vector<uint8_t>(extraMips.begin() + offset, extraMips.begin() + offset + levelSize) });
                offset += levelSize;
            }
        }

        outProxyHandle = Context::get().getRenderFrontend().allocateProxyHandle<ProxyType::Texture>();
        TextureProxyHandle proxyHandle = outProxyHandle;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle, mips = std::move(uploadMips), texWidth, texHeight, mipLevels, textureHandle = &outHandle](FrameContext& context) mutable
            {
                rhi::TextureDesc desc;
                desc.type = rhi::TextureType::Texture_2D;
                desc.format = rhi::TextureFormat::RGBA8_UNORM;
                desc.extent = { texWidth, texHeight, 1 };
                desc.mipCount = mipLevels;
                desc.layerCount = 1;
                desc.usage = rhi::TextureUsage::Transfer_Dst | rhi::TextureUsage::Sampled;

                context.getProxyManager().createProxy(proxyHandle, desc);
                TextureProxy* proxy = context.getProxyManager().getProxy<ProxyType::Texture>(proxyHandle);
                for (auto& mip : mips)
                    proxy->stageUpload(std::move(mip.data), mip.level, 0, 1);
                textureHandle->update(proxy->getTextureView());
            }
        );
    }

    void ThumbnailProvider::shutdown()
    {
        if (mStopped)
            return;
        for (auto& request : mImageRequests)
            if (!request.cancelled || !request.cancelled())
                request.callback({}, "Thumbnail provider is shutting down.");
        mImageRequests.clear();
        mActiveTask.reset();
        mActiveRequest.reset();
        std::deque<QueuedTask> abandonedWorkerTasks;
        std::deque<QueuedTask> abandonedMainTasks;
        {
            std::lock_guard lock(mJobMutex);
            mStopping = true;
            abandonedWorkerTasks.swap(mWorkerTasks);
            abandonedMainTasks.swap(mMainThreadTasks);
        }
        mJobCondition.notify_one();
        abandonedWorkerTasks.clear();
        abandonedMainTasks.clear();
        if (mWorker.joinable())
            mWorker.join();
        mCompletedJobs.clear();
        mPendingRequests.clear();
        mStopped = true;

        mFolderIconHandle.reset();
        mAssetIconHandle.reset();
        destroyThumbnailProxy(mFolderIconProxyHandle);
        destroyThumbnailProxy(mAssetIconProxyHandle);
        mFolderIconProxyHandle.reset();
        mAssetIconProxyHandle.reset();

        for (auto& [guid, thumbnail] : mGpuThumbnails)
        {
            thumbnail.handle->reset();
            destroyThumbnailProxy(thumbnail.proxyHandle);
            thumbnail.proxyHandle.reset();
        }
        mGpuThumbnails.clear();
    }

    void ThumbnailProvider::collectPrepareTextures(std::vector<TextureProxyHandle>& out)
    {
        if (mFolderIconProxyHandle.isValid())
            out.push_back(mFolderIconProxyHandle);
        if (mAssetIconProxyHandle.isValid())
            out.push_back(mAssetIconProxyHandle);
        for (auto& [guid, thumbnail] : mGpuThumbnails)
        {
            if (thumbnail.proxyHandle.isValid())
                out.push_back(thumbnail.proxyHandle);
        }
    }

    void ThumbnailProvider::update() noexcept
    {
        ++mCurrentFrame;
        mThumbnailBudgetThisFrame = kMaxNewRequestsPerFrame;
        for (auto it = mPendingRequests.begin(); it != mPendingRequests.end();)
        {
            if (mCurrentFrame - it->second->lastRequestedFrame > 2)
            {
                it->second->cancelled.store(true, std::memory_order_relaxed);
                it = mPendingRequests.erase(it);
            }
            else
                ++it;
        }
        std::deque<QueuedTask> discardedTasks;
        QueuedTask mainTask;
        {
            std::lock_guard lock(mJobMutex);
            auto removeCancelled = [&discardedTasks](std::deque<QueuedTask>& tasks)
            {
                for (auto it = tasks.begin(); it != tasks.end();)
                {
                    if (it->request->cancelled.load(std::memory_order_relaxed))
                    {
                        discardedTasks.emplace_back();
                        std::swap(discardedTasks.back(), *it);
                        it = tasks.erase(it);
                    }
                    else
                        ++it;
                }
            };
            removeCancelled(mWorkerTasks);
            removeCancelled(mMainThreadTasks);
            if (!mMainThreadTasks.empty())
            {
                std::swap(mainTask, mMainThreadTasks.front());
                mMainThreadTasks.pop_front();
            }
        }
        // Task captures may own large pixel buffers; release them outside the lock.
        discardedTasks.clear();
        collectCompletedThumbnails();
        updateGeneration();
        if (mainTask.request && !mainTask.request->cancelled.load(std::memory_order_relaxed))
        {
            try { mainTask.run(); }
            catch (...) { finishRequest(mainTask.request); }
        }
        evictLeastRecentlyUsedThumbnails();
        updateThumbnailRequests();
    }

    void ThumbnailProvider::requestThumbnailPng(Guid assetGuid, ThumbnailCallback callback, std::function<bool()> cancelled)
    {
        if (mStopped || mStopping)
        {
            callback({}, "Thumbnail provider is shutting down.");
            return;
        }
        mImageRequests.push_back({assetGuid, std::move(callback), std::move(cancelled), std::chrono::steady_clock::now() + std::chrono::seconds(50)});
    }

    void ThumbnailProvider::updateThumbnailRequests()
    {
        for (auto it = mImageRequests.begin(); it != mImageRequests.end();)
        {
            if (it->cancelled && it->cancelled())
            {
                it = mImageRequests.erase(it);
                continue;
            }
            std::string error;
            std::vector<uint8_t> png;
            Asset* asset = Context::get().getAssetManager().getAsset(it->guid);
            IThumbnailGenerator* generator = nullptr;
            if (!asset || !asset->getRootClass())
                error = "Asset no longer exists or has no root type.";
            else
            {
                for (const auto& candidate : mGenerators)
                    if (candidate->supports(*asset->getRootClass()))
                    {
                        generator = candidate.get();
                        break;
                    }
                if (!generator)
                    error = "This asset type does not support thumbnails.";
                else if (!generator->canGenerate(*asset))
                    error = "Thumbnail generation is unavailable for this asset; save its changes first.";
                else if (std::chrono::steady_clock::now() >= it->deadline)
                    error = "Thumbnail generation timed out.";
                else
                {
                    getThumbnail(asset);
                    const auto key = computeThumbnailKey(it->guid, asset->getPhysicalPath());
                    auto failed = mFailedGenerationKeys.find(it->guid);
                    auto thumbnail = mGpuThumbnails.find(it->guid);
                    if (failed != mFailedGenerationKeys.end() && failed->second == key)
                        error = "Thumbnail generation failed.";
                    else if (thumbnail != mGpuThumbnails.end() && thumbnail->second.key == key && !thumbnail->second.pixels.empty())
                    {
                        int size = 0;
                        unsigned char* bytes = stbi_write_png_to_mem(thumbnail->second.pixels.data(), static_cast<int>(kThumbnailSize) * 4,
                            static_cast<int>(kThumbnailSize), static_cast<int>(kThumbnailSize), 4, &size);
                        if (!bytes)
                            error = "Failed to encode thumbnail as PNG.";
                        else
                        {
                            png.assign(bytes, bytes + size);
                            free(bytes);
                        }
                    }
                }
            }
            if (!error.empty() || !png.empty())
            {
                auto callback = std::move(it->callback);
                it = mImageRequests.erase(it);
                callback(std::move(png), std::move(error));
            }
            else
                ++it;
        }
    }

    void ThumbnailProvider::prepareGeneration(Request request)
    {
        Asset* asset = Context::get().getAssetManager().getAsset(request->guid);
        if (!asset || asset->getPhysicalPath() != request->physicalPath ||
            computeThumbnailKey(request->guid, request->physicalPath) != request->key)
        {
            request->cancelled.store(true, std::memory_order_relaxed);
            mPendingRequests.erase(request->guid);
            return;
        }
        if (!request->generator->canGenerate(*asset))
        {
            request->cancelled.store(true, std::memory_order_relaxed);
            mPendingRequests.erase(request->guid);
            return;
        }
        if (request->task)
        {
            if (mActiveTask)
                enqueueMainThreadTask(request, [this, request] { prepareGeneration(request); });
            else
            {
                mActiveTask = std::move(request->task);
                mActiveRequest = request;
            }
            return;
        }
        auto preparation = request->generator->prepare(*asset);
        if (auto* task = std::get_if<std::unique_ptr<IThumbnailGenerator::Task>>(&preparation))
        {
            if (!*task)
            {
                finishRequest(request, {}, {}, true);
                return;
            }
            request->task = std::move(*task);
            if (mActiveTask)
                enqueueMainThreadTask(request, [this, request] { prepareGeneration(request); });
            else
            {
                mActiveTask = std::move(request->task);
                mActiveRequest = request;
            }
            return;
        }
        auto work = std::move(std::get<IThumbnailGenerator::Work>(preparation));
        if (!work)
        {
            finishRequest(request);
            return;
        }
        enqueueWorkerTask(request, [this, request, work = std::move(work)]
        {
            auto pixels = work();
            if (request->cancelled.load(std::memory_order_relaxed))
                return;
            if (!pixels || pixels->size() != static_cast<size_t>(kThumbnailSize) * kThumbnailSize * 4)
            {
                finishRequest(request);
                return;
            }
            saveThumbnailPixels(request->key, *pixels);
            finishRequest(request, buildThumbnailMips(std::move(*pixels)));
        });
    }

    void ThumbnailProvider::updateGeneration()
    {
        if (!mActiveTask)
            return;
        Request request = mActiveRequest;
        Asset* asset = Context::get().getAssetManager().getAsset(request->guid);
        auto pending = mPendingRequests.find(request->guid);
        if (request->cancelled.load(std::memory_order_relaxed) || pending == mPendingRequests.end() ||
            pending->second != request || !asset || asset->getPhysicalPath() != request->physicalPath ||
            computeThumbnailKey(request->guid, request->physicalPath) != request->key || !request->generator->canGenerate(*asset))
        {
            if (pending != mPendingRequests.end() && pending->second == request)
                mPendingRequests.erase(pending);
            request->cancelled.store(true, std::memory_order_relaxed);
            mActiveTask.reset();
            mActiveRequest.reset();
            return;
        }
        IThumbnailGenerator::Result result;
        try { result = mActiveTask->update(); }
        catch (...) { result.status = IThumbnailGenerator::Status::Retry; }
        if (result.status == IThumbnailGenerator::Status::Pending)
            return;
        mActiveTask.reset();
        mActiveRequest.reset();
        if (result.status != IThumbnailGenerator::Status::Success || result.pixels.size() != size_t(kThumbnailSize) * kThumbnailSize * 4)
        {
            finishRequest(request, {}, {}, result.status != IThumbnailGenerator::Status::Failed);
            return;
        }
        enqueueWorkerTask(request, [this, request, pixels = std::move(result.pixels)]() mutable
        {
            auto mips = buildThumbnailMips(pixels);
            finishRequest(request, std::move(mips), std::move(pixels));
        });
    }

    ImTextureID ThumbnailProvider::getThumbnail(Asset* asset)
    {
        if (!asset || !asset->getRootClass())
            return 0;
        Class* rootClass = asset->getRootClass();
        IThumbnailGenerator* generator = nullptr;
        for (const auto& candidate : mGenerators)
        {
            if (candidate->supports(*rootClass))
            {
                generator = candidate.get();
                break;
            }
        }
        if (!generator)
            return 0;

        Guid guid = asset->getRootGuid();
        if (!generator->canGenerate(*asset))
            return 0;
        const auto& path = asset->getPhysicalPath();
        uint128_t key = computeThumbnailKey(guid, path);
        if (auto it = mGpuThumbnails.find(guid); it != mGpuThumbnails.end())
        {
            if (it->second.key == key)
            {
                it->second.lastUsedFrame = mCurrentFrame;
                return it->second.handle->get();
            }
            it->second.handle->reset();
            destroyThumbnailProxy(it->second.proxyHandle);
            mGpuThumbnails.erase(it);
        }
        if (auto it = mPendingRequests.find(guid); it != mPendingRequests.end())
        {
            if (it->second->key == key && it->second->physicalPath == path)
            {
                it->second->lastRequestedFrame = mCurrentFrame;
                return 0;
            }
            it->second->cancelled.store(true, std::memory_order_relaxed);
            mPendingRequests.erase(it);
        }
        if (auto it = mFailedGenerationKeys.find(guid); it != mFailedGenerationKeys.end() && it->second == key)
            return 0;
        if (auto it = mRetryFrames.find(guid); it != mRetryFrames.end() && it->second.key == key && mCurrentFrame < it->second.frame)
            return 0;
        if (mThumbnailBudgetThisFrame <= 0 || mPendingRequests.size() >= kMaxPendingThumbnails)
            return 0;

        auto request = std::make_shared<ThumbnailRequest>();
        request->guid = guid;
        request->generator = generator;
        request->key = key;
        request->physicalPath = path;
        request->lastRequestedFrame = mCurrentFrame;
        --mThumbnailBudgetThisFrame;
        mPendingRequests[guid] = request;
        enqueueWorkerTask(request, [this, request]
        {
            auto pixels = tryLoadThumbnailPixels(request->key);
            if (request->cancelled.load(std::memory_order_relaxed))
                return;
            if (pixels)
                finishRequest(request, buildThumbnailMips(std::move(*pixels)));
            else
                enqueueMainThreadTask(request, [this, request] { prepareGeneration(request); });
        });
        return 0;
    }

    void ThumbnailProvider::evictLeastRecentlyUsedThumbnails()
    {
        if (mGpuThumbnails.size() <= kMaxGpuThumbnails)
            return;

        std::vector<Guid> byAge;
        byAge.reserve(mGpuThumbnails.size());
        for (auto& [guid, thumbnail] : mGpuThumbnails)
            byAge.push_back(guid);
        std::sort(byAge.begin(), byAge.end(), [this](Guid a, Guid b)
        {
            return mGpuThumbnails.at(a).lastUsedFrame < mGpuThumbnails.at(b).lastUsedFrame;
        });

        size_t evictCount = mGpuThumbnails.size() - kMaxGpuThumbnails;
        for (size_t i = 0; i < evictCount; ++i)
        {
            auto it = mGpuThumbnails.find(byAge[i]);
            it->second.handle->reset();
            destroyThumbnailProxy(it->second.proxyHandle);
            mGpuThumbnails.erase(it);
        }
    }

    uint128_t ThumbnailProvider::computeThumbnailKey(Guid guid, const std::filesystem::path& physicalPath) const
    {
        uint128_t key{};
        Hash::combine(key, guid);
        std::error_code ec;
        auto mtime = std::filesystem::last_write_time(physicalPath, ec);
        int64_t mtimeCount = ec ? 0 : mtime.time_since_epoch().count();
        Hash::combine(key, mtimeCount);
        return key;
    }

    std::optional<std::vector<uint8_t>> ThumbnailProvider::tryLoadThumbnailPixels(uint128_t key) const
    {
        std::optional<std::vector<uint8_t>> pngBytes = mThumbnailDiskCache.tryLoad(key);
        if (!pngBytes)
            return std::nullopt;

        int width = 0, height = 0, channels = 0;
        stbi_uc* pixels = stbi_load_from_memory(pngBytes->data(), static_cast<int>(pngBytes->size()), &width, &height, &channels, STBI_rgb_alpha);
        if (!pixels)
            return std::nullopt;

        if (width != static_cast<int>(kThumbnailSize) || height != static_cast<int>(kThumbnailSize))
        {
            stbi_image_free(pixels);
            return std::nullopt;
        }

        std::vector<uint8_t> rgba8(pixels, pixels + static_cast<size_t>(width) * height * 4);
        stbi_image_free(pixels);
        return rgba8;
    }

    void ThumbnailProvider::saveThumbnailPixels(uint128_t key, std::span<const uint8_t> rgba8) const
    {
        int pngSize = 0;
        unsigned char* pngData = stbi_write_png_to_mem(rgba8.data(), static_cast<int>(kThumbnailSize) * 4, static_cast<int>(kThumbnailSize), static_cast<int>(kThumbnailSize), 4, &pngSize);
        if (!pngData)
            return;

        mThumbnailDiskCache.save(key, std::span<const uint8_t>(pngData, static_cast<size_t>(pngSize)));
        free(pngData);
    }

    void ThumbnailProvider::enqueueWorkerTask(Request request, std::function<void()> task)
    {
        {
            std::lock_guard lock(mJobMutex);
            if (mStopping || request->cancelled.load(std::memory_order_relaxed))
                return;
            mWorkerTasks.push_back({std::move(request), std::move(task)});
        }
        mJobCondition.notify_one();
    }

    void ThumbnailProvider::enqueueMainThreadTask(Request request, std::function<void()> task)
    {
        std::lock_guard lock(mJobMutex);
        if (!mStopping && !request->cancelled.load(std::memory_order_relaxed))
            mMainThreadTasks.push_back({std::move(request), std::move(task)});
    }

    void ThumbnailProvider::finishRequest(Request request, std::vector<UploadMip> mips, std::vector<uint8_t> pixelsToSave, bool retry)
    {
        std::lock_guard lock(mJobMutex);
        if (!mStopping && !request->cancelled.load(std::memory_order_relaxed))
            mCompletedJobs.push_back({std::move(request), !mips.empty(), retry, std::move(mips), std::move(pixelsToSave)});
    }

    void ThumbnailProvider::workerMain()
    {
        for (;;)
        {
            QueuedTask job;
            {
                std::unique_lock lock(mJobMutex);
                mJobCondition.wait(lock, [this] { return mStopping || !mWorkerTasks.empty(); });
                if (mStopping)
                    return;
                job = std::move(mWorkerTasks.front());
                mWorkerTasks.pop_front();
            }
            if (job.request->cancelled.load(std::memory_order_relaxed))
                continue;
            try { job.run(); }
            catch (...) { finishRequest(job.request); }
        }
    }

    void ThumbnailProvider::collectCompletedThumbnails()
    {
        std::deque<ThumbnailResult> completed;
        {
            std::lock_guard lock(mJobMutex);
            completed.swap(mCompletedJobs);
        }
        for (auto& result : completed)
        {
            auto& request = result.request;
            auto pending = mPendingRequests.find(request->guid);
            if (pending == mPendingRequests.end() || pending->second != request)
                continue;
            mPendingRequests.erase(pending);
            Asset* asset = Context::get().getAssetManager().getAsset(request->guid);
            if (request->cancelled.load(std::memory_order_relaxed) || !asset ||
                computeThumbnailKey(request->guid, request->physicalPath) != request->key ||
                !request->generator->canGenerate(*asset))
                continue;
            if (!result.generated)
            {
                if (result.retry)
                    mRetryFrames[request->guid] = { request->key, mCurrentFrame + 60 };
                else
                    mFailedGenerationKeys[request->guid] = request->key;
                continue;
            }
            mFailedGenerationKeys.erase(request->guid);
            mRetryFrames.erase(request->guid);
            if (!result.pixelsToSave.empty())
            {
                enqueueWorkerTask(request, [this, request, pixels = std::move(result.pixelsToSave)]
                {
                    saveThumbnailPixels(request->key, pixels);
                });
            }
            uploadThumbnail(request->guid, std::move(result.mips));
            mGpuThumbnails.at(request->guid).key = request->key;
        }
    }
    std::vector<ThumbnailProvider::UploadMip> ThumbnailProvider::buildThumbnailMips(std::vector<uint8_t> rgba8)
    {
        std::vector<uint8_t> extraMips = generateThumbnailMipChain<true>(rgba8, kThumbnailSize, kThumbnailSize, kThumbnailMipLevels);
        std::vector<UploadMip> uploadMips;
        uploadMips.reserve(kThumbnailMipLevels);
        uploadMips.push_back(UploadMip{ 0, std::move(rgba8) });
        {
            uint32_t mipEdge = kThumbnailSize;
            size_t offset = 0;
            for (uint32_t level = 1; level < kThumbnailMipLevels; ++level)
            {
                mipEdge = std::max(mipEdge >> 1, 1u);
                size_t levelSize = static_cast<size_t>(mipEdge) * mipEdge * 4;
                uploadMips.push_back(UploadMip{ level, std::vector<uint8_t>(extraMips.begin() + offset, extraMips.begin() + offset + levelSize) });
                offset += levelSize;
            }
        }

        return uploadMips;
    }

    void ThumbnailProvider::uploadThumbnail(Guid guid, std::vector<UploadMip> uploadMips)
    {
        GpuThumbnail& entry = mGpuThumbnails[guid];
        entry.pixels = uploadMips.front().data;
        entry.lastUsedFrame = mCurrentFrame;
        entry.proxyHandle = Context::get().getRenderFrontend().allocateProxyHandle<ProxyType::Texture>();
        TextureProxyHandle proxyHandle = entry.proxyHandle;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle, mips = std::move(uploadMips), handle = entry.handle](FrameContext& context) mutable
            {
                rhi::TextureDesc desc;
                desc.type = rhi::TextureType::Texture_2D;
                // encodeLinearToRGBA8() 已经把像素编码成直接显示语义的字节, 理由同 loadIconTexture()
                // 的注释——这里不需要、也不能再让 GPU 采样时做一次 sRGB 解码。
                desc.format = rhi::TextureFormat::RGBA8_UNORM;
                desc.extent = { kThumbnailSize, kThumbnailSize, 1 };
                desc.mipCount = kThumbnailMipLevels;
                desc.layerCount = 1;
                desc.usage = rhi::TextureUsage::Transfer_Dst | rhi::TextureUsage::Sampled;

                context.getProxyManager().createProxy(proxyHandle, desc);
                TextureProxy* proxy = context.getProxyManager().getProxy<ProxyType::Texture>(proxyHandle);
                for (auto& mip : mips)
                    proxy->stageUpload(std::move(mip.data), mip.level, 0, 1);
                handle->update(proxy->getTextureView());
            }
        );
    }

    void ThumbnailProvider::destroyThumbnailProxy(TextureProxyHandle handle) noexcept
    {
        if (!handle.isValid())
            return;

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [handle](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(handle);
            }
        );
        renderFrontend.freeProxyHandle(handle);
    }
}
