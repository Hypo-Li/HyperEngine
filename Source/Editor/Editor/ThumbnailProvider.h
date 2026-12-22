#pragma once
#include "ThumbnailGenerator.h"
#include <HypImGui/ImGuiTextureHandle.h>
#include <RenderBase/Proxy/ProxyHandle.h>

#include <Core/Common/DerivedDataCache.h>
#include <Core/Common/Guid.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace hyp
{
    class Asset;
}

namespace hyp::ed
{
    // 引擎里的"给我一张能代表这个东西的图"统一入口——两类图共用同一个类, 因为两者的 GPU
    // 生命周期管理(跟 Context/RenderBackend 绑定, 见下)完全一样, 分成两个类只会让这套
    // 生命周期代码重复一份:
    //   - Icon: 跟资产具体内容无关的通用占位符(文件夹、"拿不到缩略图时"的资产默认图),
    //     同类图全局共用一张, 构造时一次性加载。
    //   - Thumbnail: 按资产自己的实际内容生成的、每个资产各不相同的预览图(支持 Texture2D
    //     及 TextureCube, 后者还原成等距柱状投影), 后台生成 + 磁盘缓存 + 每帧限额, 见
    //     getThumbnail()。GPU 侧常驻表有数量上限, 超过时淘汰最久没被用到的, 见
    //     evictLeastRecentlyUsedThumbnails()。
    class ThumbnailProvider
    {
    public:
        ThumbnailProvider();
        ~ThumbnailProvider();

        // 必须在 Context/RenderBackend(VMA 分配器)销毁之前、由持有者(Editor)显式调用——
        // 见类注释。之前这两张图标是 AssetBrowser 的普通成员, 随 mWindowManager.clear() 在
        // Engine::shutdown() 之前被销毁, 时机是对的, 这里延续同样的做法。
        void shutdown();

        // 这里管理的所有纹理(两张通用图标 + 已生成的按资产缩略图)只给 ImGui::Image() 用,
        // 从不绑到任何 Material 上, 没有别的地方会替它们调 TextureProxy::prepare() 把
        // stageUpload() 排的数据传上 GPU——调用方(目前是 Editor.cpp 里的 EditorPresent pass)
        // 需要在自己的 command list 上手动补一次。
        void collectPrepareTextures(std::vector<TextureProxyHandle>& out);

        ImTextureID getFolderIcon() const noexcept
        {
            return mFolderIconHandle.get();
        }

        ImTextureID getDefaultThumbnail() const noexcept
        {
            return mAssetIconHandle.get();
        }

        // Editor 每帧在 ImGui 绘制前调一次, 领取已完成任务并重置提交配额。
        // 不能挂在某个窗口的绘制函数里: 窗口没显示时配额和 LRU 帧计数就都停了。
        void update() noexcept;

        // 不支持的资产、任务尚未完成、生成失败或本帧提交配额用完时返回 0。
        // 返回非 0 时固定是 kThumbnailSize 见方像素, 非方形内容已经居中 pad 过。
        ImTextureID getThumbnail(Asset* asset);

        using ThumbnailCallback = std::function<void(std::vector<uint8_t>, std::string)>;
        void requestThumbnailPng(Guid assetGuid, ThumbnailCallback callback, std::function<bool()> cancelled);

    private:
        void loadIconTexture(const std::filesystem::path& pngPath, ImGuiTextureHandle& outHandle, TextureProxyHandle& outProxyHandle);

        // key 包含资产及其已保存依赖的 GUID 和文件修改时间; blob 是 PNG 字节。
        uint128_t computeThumbnailKey(Guid guid, const std::filesystem::path& physicalPath) const;
        std::optional<std::vector<uint8_t>> tryLoadThumbnailPixels(uint128_t key) const;
        void saveThumbnailPixels(uint128_t key, std::span<const uint8_t> rgba8) const;

        struct UploadMip
        {
            uint32_t level;
            std::vector<uint8_t> data;
        };

        struct ThumbnailRequest
        {
            Guid guid;
            uint128_t key;
            std::filesystem::path physicalPath;
            IThumbnailGenerator* generator = nullptr;
            std::unique_ptr<IThumbnailGenerator::Task> task;
            std::atomic<bool> cancelled{false};
            uint64_t lastRequestedFrame = 0; // main thread only
        };
        using Request = std::shared_ptr<ThumbnailRequest>;

        struct QueuedTask
        {
            Request request;
            std::function<void()> run;
        };

        struct ThumbnailResult
        {
            Request request;
            bool generated = false;
            bool retry = false;
            std::vector<UploadMip> mips;
            std::vector<uint8_t> pixelsToSave;
        };

        void enqueueWorkerTask(Request request, std::function<void()> task);
        void enqueueMainThreadTask(Request request, std::function<void()> task);
        void finishRequest(Request request, std::vector<UploadMip> mips = {}, std::vector<uint8_t> pixelsToSave = {}, bool retry = false);
        void prepareGeneration(Request request);
        void updateGeneration();
        void workerMain();
        void collectCompletedThumbnails();
        void updateThumbnailRequests();
        static std::vector<UploadMip> buildThumbnailMips(std::vector<uint8_t> rgba8);

        void uploadThumbnail(Guid guid, std::vector<UploadMip> mips);

        // uploadThumbnail() 直接建的 TextureProxy, 生命周期不归任何 Texture2D 管——按
        // Texture::~Texture() 同样的顺序手动销毁: 先把销毁命令排进渲染线程, 再当场把 handle
        // 还给 ProxyHandleAllocator(此时对应的 GPU 资源实际销毁还没跑, 但 handle 索引可以
        // 立即复用, 跟 Texture 那边的既有约定一致)。
        void destroyThumbnailProxy(TextureProxyHandle handle) noexcept;

        // mGpuThumbnails 超过上限时按 lastUsedFrame 淘汰最旧的一批, 给 SceneView 视口/
        // TextureEditor 预览这些别的 ImGui 纹理注册留出配额, 不会把 ImGui 后端的描述符池
        // 占满(见 ImGuiBackend.cpp 里 DescriptorPoolSize 的注释)。
        void evictLeastRecentlyUsedThumbnails();

    private:
        ImGuiTextureHandle mFolderIconHandle;
        TextureProxyHandle mFolderIconProxyHandle;
        ImGuiTextureHandle mAssetIconHandle;
        TextureProxyHandle mAssetIconProxyHandle;

        DerivedDataCache mThumbnailDiskCache;
        std::vector<std::unique_ptr<IThumbnailGenerator>> mGenerators;

        struct GpuThumbnail
        {
            std::shared_ptr<ImGuiTextureHandle> handle = std::make_shared<ImGuiTextureHandle>();
            TextureProxyHandle proxyHandle;
            uint128_t key{};
            uint64_t lastUsedFrame = 0;
            std::vector<uint8_t> pixels;
        };
        std::unordered_map<Guid, GpuThumbnail> mGpuThumbnails;
        struct ImageRequest
        {
            Guid guid;
            ThumbnailCallback callback;
            std::function<bool()> cancelled;
            std::chrono::steady_clock::time_point deadline;
        };
        std::vector<ImageRequest> mImageRequests;
        int mThumbnailBudgetThisFrame = 0;
        uint64_t mCurrentFrame = 0;

        // 记录"这个 guid 在这个 key 下生成失败过"(比如格式暂不支持)——没有这张表的话,
        // 每一帧只要预算够就会重新尝试一次完整生成(现查 Asset、解压 BulkData), 对一个
        // 永远不会成功的资产来说等于每帧都在做无用功。value 是失败当时的
        // computeThumbnailKey(), 资产或依赖变化时自然不再匹配, 会重新尝试一次。
        std::unordered_map<Guid, uint128_t> mFailedGenerationKeys;
        struct Retry
        {
            uint128_t key{};
            uint64_t frame = 0;
        };
        std::unordered_map<Guid, Retry> mRetryFrames;
        std::unordered_map<Guid, Request> mPendingRequests;
        std::unique_ptr<IThumbnailGenerator::Task> mActiveTask;
        Request mActiveRequest;
        std::mutex mJobMutex;
        std::condition_variable mJobCondition;
        std::deque<QueuedTask> mWorkerTasks;
        std::deque<QueuedTask> mMainThreadTasks;
        std::deque<ThumbnailResult> mCompletedJobs;
        std::thread mWorker;
        bool mStopping = false;
        bool mStopped = false;
    };
}
