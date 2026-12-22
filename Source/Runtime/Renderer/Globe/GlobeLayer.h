#pragma once
#include <RenderBase/RenderBackend.h>

#include <Core/Common/RefCounted.h>
#include <Core/Geospatial/Globe/GlobeTile.h>
#include <Core/Geospatial/Globe/GlobeTileCache.h>
#include <Core/Geospatial/Globe/GlobeTileLoader.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>
#include <RHI/Texture.h>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace hyp
{
    // 每个图层的目标数组槽位数, 即每个图层最多同时驻留多少块瓦片
    inline constexpr uint32_t kGlobeLayerSlotCount = 256;
    // 影像瓦片的边长; 高程瓦片固定为 kGlobeElevationTileSize
    inline constexpr uint32_t kGlobeImageryTileSize = 256;

    // 一个纹理数组(每个槽位放一块瓦片), 以及本帧内容发生变化的槽位(需要重新生成 mip)。
    // dirtySlotBuffer 是把变化的槽位号上传到 GPU 的缓冲, mip 生成着色器据此只处理变化的槽位。
    struct GlobeTextureArray
    {
        TRefCountPtr<rhi::Texture> texture;
        TRefCountPtr<rhi::TextureView> storageView;
        TRefCountPtr<rhi::Buffer> dirtySlotBuffer;
        std::vector<uint32_t> dirtySlots;
        uint32_t slotCount = 0;
        uint32_t mipCount = 1;
        uint32_t tileSize = 0;
        bool initialized = false;
    };

    // 一个瓦片纹理数组的描述: 每个槽位是 tileSize × tileSize, 可采样(着色器读)、可作存储(mip 生成和重投影写)、可作传输目标(上传)
    rhi::TextureDesc makeGlobeTextureArrayDesc(uint32_t slotCount, rhi::TextureFormat format, uint32_t mipCount, uint32_t tileSize);

    // 一个图层(影像或高程)的全部资源: 数据源的加载器、CPU 侧的槽位簿记和请求规划(GlobeTileCache)、
    // 目标数组、墨卡托源数组和重投影任务缓冲。影像和高程各有若干个, 流程完全一样, 区别只在纹理格式、边长和是否留住像素。
    //
    // 一个图层在设置数据源时创建, 数据源被清除时销毁(GPU 资源走延迟释放); 没有图层的位置由 GlobeManager 绑定占位纹理。
    class GlobeLayer
    {
    public:
        // source 必须有 fetcher
        GlobeLayer(RenderBackend& renderBackend, GlobeLayerKind kind, GlobeLayerSource source);

        ~GlobeLayer();

        GlobeLayer(const GlobeLayer&) = delete;
        GlobeLayer& operator=(const GlobeLayer&) = delete;

        GlobeLayerKind getKind() const noexcept
        {
            return mKind;
        }

        // 替换数据源: 丢掉旧的加载器和缓存, 按新数据源重建, 目标数组保留
        void setSource(GlobeLayerSource source);

        GlobeTileCache& getCache() noexcept
        {
            return *mCache;
        }

        // 目标数组: 着色器采样的就是它, 每个槽位一块经纬度瓦片
        GlobeTextureArray& getTarget() noexcept
        {
            return mTarget;
        }

        // 着色器采样目标数组用的视图(影像按 sRGB 解释)
        const rhi::TextureView* getSampleView() const noexcept
        {
            return mSampleView.get();
        }

        // 只有墨卡托数据才有: 存放下载来的墨卡托源瓦片, 由重投影任务读取; 经纬度数据返回空
        GlobeTextureArray* getSourceArray() noexcept
        {
            return mSource.texture ? &mSource : nullptr;
        }

        rhi::Buffer* getJobBuffer() noexcept
        {
            return mJobBuffer.get();
        }

        uint32_t getReprojectJobCount() const noexcept
        {
            return static_cast<uint32_t>(mWork.reprojectJobs.size());
        }

        // 驻留集合变化的版本, 见 GlobeTileCache::getStateVersion
        uint64_t getStateVersion() const noexcept
        {
            return mCache->getStateVersion();
        }

        // 没有待下载的请求、没有在途的加载、也没有等待重试的失败: 此时视图的选择结果只取决于视图自己
        bool isIdle() const noexcept
        {
            return mWanted.empty() && mLoader->getPendingCount() == 0 && !mCache->hasFailures();
        }

        // 本帧是否有需要 GPU 去做的 mip 生成或重投影
        bool hasWork() const noexcept
        {
            return !mTarget.dirtySlots.empty() || !mSource.dirtySlots.empty();
        }

        // 每帧的 CPU 流程, 在本帧所有视图登记完请求之后调用: 缓存把请求排成下载清单 → 交给加载器(它会取消不再需要的在途请求)
        // → 缓存收取已完成的瓦片、创建重投影任务 → 汇总哪些槽位变了 → 缓存帧末推进。
        void update();

        // 把本帧的 GPU 工作录进命令列表:
        //   ① 首次使用的数组先从"未定义"切到"可采样"状态;
        //   ② 上传新到的目标瓦片和源瓦片;
        //   ③ 上传"变化的槽位号"(mip 生成着色器据此只处理这些槽位);
        //   ④ 有墨卡托重投影任务时, 转成 GPU 格式上传到任务缓冲。
        // 真正的 mip 生成和重投影计算由 GlobeImageryPass 在 render graph 里执行。
        void prepare(rhi::CommandList& cmdList);

        // 在经纬度处查询高程(CPU 侧, 未乘夸张系数)
        bool sampleElevation(double longitudeDeg, double latitudeDeg, GlobeElevationSample& sample)
        {
            return mCache->sampleElevation(longitudeDeg, latitudeDeg, sample);
        }

    private:
        GlobeTextureArray createTextureArray(const rhi::TextureDesc& desc);

        void createSourceArray(uint32_t slotCount);

        void releaseSourceArray();

        void collectDirtySlots();

        void uploadSlots(rhi::CommandList& cmdList, GlobeTextureArray& array, std::span<const GlobeTileUpload> uploads);

        void uploadStorageBuffer(rhi::CommandList& cmdList, rhi::Buffer* buffer, const void* data, uint64_t byteSize);

    private:
        RenderBackend& mRenderBackend;
        GlobeLayerKind mKind;

        GlobeTextureArray mTarget;
        GlobeTextureArray mSource;
        TRefCountPtr<rhi::TextureView> mSampleView;
        // 本帧重投影任务的 GPU 缓冲
        TRefCountPtr<rhi::Buffer> mJobBuffer;

        // CPU 侧: 槽位簿记和请求规划、后台加载器
        std::unique_ptr<GlobeTileCache> mCache;
        std::unique_ptr<GlobeTileLoader> mLoader;
        // 本帧缓存产出的上传和重投影工作, prepare 时执行
        GlobeTileGpuWork mWork;
        // 本帧规划出的下载清单
        std::vector<GlobeTileCoord> mWanted;

        rhi::TextureFormat mSourceFormat;
        // 目标数组和源数组的瓦片边长, 加载器输出的瓦片必须是这个边长
        uint32_t mTileSize;
        // 级别小于这个值的瓦片永不淘汰
        uint32_t mPinnedLevelCount;
        // 不为 0 时加载器把解码出的瓦片缩放到这个边长, 为 0 时由像素转换负责重采样
        uint32_t mLoaderTileSize;
        // 缓存槽位留住加载出的像素, 供高程查询在 CPU 侧采样
        bool mRetainPixels;
    };
}
