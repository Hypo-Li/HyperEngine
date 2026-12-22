#pragma once
#include "GlobeTile.h"
#include "GlobeTileLoader.h"
#include "GlobeTilePool.h"
#include "GlobeTileRequester.h"
#include "GlobeTileSelector.h"
#include "WebMercator.h"

#include <Core/Math/Vector.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace hyp
{
    // 一次上传: 把 pixels 放进纹理数组的第 slot 层; 像素是 RGBA8(影像)或 float(高程), 边长固定
    struct GlobeTileUpload
    {
        uint32_t slot;
        std::shared_ptr<const std::vector<uint8_t>> pixels;
    };

    // 一次墨卡托重投影任务: 把若干行墨卡托源瓦片重采样成一块经纬度目标瓦片, 参数交给 GPU 的重投影着色器。
    // 墨卡托瓦片的纬度间隔不均匀, 而地球瓦片是等经纬度的, 所以不能直接用, 必须重投影。
    struct GlobeTileReprojectJob
    {
        uint32_t targetSlot;
        // 源瓦片的位置: 同一列、连续的若干行
        MercatorSources sources;
        MercatorReprojectParams params;
        // 每一行源瓦片在源数组里的层号
        std::array<uint32_t, kMercatorMaxSourceRows> sourceSlots;
    };

    // 缓存本帧产出的、需要渲染线程在 GPU 上完成的工作: 上传新到的瓦片和执行重投影
    struct GlobeTileGpuWork
    {
        // 直接上传到目标数组的瓦片(经纬度数据)
        std::vector<GlobeTileUpload> targetUploads;
        // 上传到源数组的瓦片(墨卡托数据, 之后由重投影任务读取)
        std::vector<GlobeTileUpload> sourceUploads;
        std::vector<GlobeTileReprojectJob> reprojectJobs;
    };

    // 一个图层(影像或高程)的数据源: 去哪取字节、怎么解码、什么投影、有多少级。由组件根据用户填写的地址模板创建。
    struct GlobeLayerSource
    {
        // 取一块瓦片的原始字节(从文件或网络)
        std::shared_ptr<IGlobeTileFetcher> fetcher;
        // 解码格式, 取自地址模板的扩展名, 如 "png"、"tif"
        std::string format;
        ImageryProjection projection = ImageryProjection::Geodetic;
        // 源数据集的最大级别, 不是地球瓦片的最大级别
        uint32_t maxLevel = 0;
        // 解码后在工作线程上对像素做的处理(比如高程要把 RGB 解码成米、重采样成 64×64)
        GlobeTileLoader::PixelConverter pixelConverter;
    };

    // 创建缓存所需的参数, 大部分从 GlobeLayerSource 和 GlobeManager 的图层配置复制而来
    struct GlobeTileCacheDesc
    {
        ImageryProjection projection = ImageryProjection::Geodetic;
        // 源数据集的最大级别, 不是地球瓦片的最大级别
        uint32_t sourceMaxLevel = 0;
        // 目标数组的槽位数, 即最多同时驻留多少块瓦片
        uint32_t targetSlotCount = 256;
        // 仅墨卡托使用: 存放源瓦片的槽位数
        uint32_t sourceSlotCount = kMercatorMaxSourceRows * 8;
        // 级别小于这个值的瓦片永不淘汰
        uint32_t pinnedLevelCount = 1;
        // 槽位留住收到的像素, 供 sampleElevation 查询; 只对高程瓦片有意义
        bool retainPixels = false;
    };

    // 一个图层(影像或高程)的 CPU 侧数据管理: 目标数组的槽位簿记(GlobeTilePool)、向加载器要什么(GlobeTileRequester)、
    // 加载完成的瓦片怎么放进槽位并产出上传清单、墨卡托数据怎么创建重投影任务、给 CPU 查询留的像素。
    // 不接触任何 GPU 资源(上传和重投影由 GlobeManager 按本类产出的工作清单去做), 只应在渲染线程使用。
    //
    // 墨卡托数据多一层: 下载来的是墨卡托源瓦片, 存在独立的源槽位池 mSourcePool 里,
    // 目标瓦片所需的全部源瓦片都到齐后, 才创建重投影任务生成目标瓦片。
    class GlobeTileCache
    {
    public:
        explicit GlobeTileCache(const GlobeTileCacheDesc& desc);

        ImageryProjection getProjection() const noexcept
        {
            return mRequester.getProjection();
        }

        uint32_t getSlotCount() const noexcept
        {
            return mPool.getSlotCount();
        }

        uint32_t getMaxLevel() const noexcept
        {
            return mRequester.getMaxLevel();
        }

        const std::vector<GlobeTileCoord>& getPinnedCoords() const noexcept
        {
            return mRequester.getPinnedCoords();
        }

        // 选择器问的这块瓦片的数据情况: 可能存在吗、自己已驻留吗、有后代已驻留吗、纹素尺度
        GlobeTileAvailability queryAvailability(const GlobeTileCoord& coord) const;

        // 视图画这块瓦片: 找到可用的数据(自己的, 没有就退到最近的已驻留祖先), 标记它本帧在用并保留父瓦片,
        // 同时登记"想要这块瓦片自己的数据"。瓦片比数据源的最大级别深时, 保留和请求的都是它在最大级别上的祖先。
        // cameraPosition 和 cameraDirection 在地球的局部空间里, 用来决定请求的优先级
        GlobeTileBinding bind(const GlobeTileCoord& coord, const double3& cameraPosition, const float3& cameraDirection);

        // 沿用上一帧的绑定时重新标记保护: 绑定用到的槽位本帧在用、瓦片的父瓦片被保留, 效果和 bind 里的标记一样
        void keep(const GlobeTileBinding& binding, const GlobeTileCoord& coord);

        // 驻留集合或不存在集合每变化一次就变大, 用来判断上一帧的绑定是否还有效
        uint64_t getStateVersion() const noexcept
        {
            return mPool.getVersion() + mRequester.getMissingVersion();
        }

        // 是否有下载失败、还在等待重试的瓦片
        bool hasFailures() const noexcept
        {
            return mRequester.hasFailures();
        }

        // 视图想画这块瓦片但它自己没有被画出来(被后代顶替): 只登记请求, 不取数据
        void want(const GlobeTileCoord& coord, const double3& cameraPosition, const float3& cameraDirection);

        // 把登记的请求排成下载清单交给调用方(再交给加载器)
        void planRequests(std::vector<GlobeTileCoord>& wanted);

        // 取出本帧已完成的瓦片放进槽位, 墨卡托时创建重投影任务
        void beginFrame(GlobeTileLoader& loader, uint32_t workBudget, GlobeTileGpuWork& work);

        // 帧末推进帧计数, 清空本帧的准入记录; 槽位的"本帧画着/保留"标记按帧号比较, 帧号一变就自动失效
        void endFrame();

        // 在经纬度处查询高程(米, 未乘夸张系数): 从最深的级别往浅找第一块已驻留且留有像素的瓦片, 在像素上插值。
        // 供相机贴地等 CPU 侧需求使用。墨卡托投影在目标瓦片所用的源瓦片上采样, 不是重投影后的结果
        bool sampleElevation(double longitudeDeg, double latitudeDeg, GlobeElevationSample& sample);

    private:
        using PixelsRef = std::shared_ptr<const std::vector<uint8_t>>;

        // 经纬度数据为 1; 墨卡托数据在高纬度被南北向拉伸, 同样的纹素实际覆盖的地面更小, 这里返回瓦片中心纬度的 cos
        double getTexelScale(const GlobeTileCoord& coord) const;

        GlobeTileCoord clampToMaxLevel(GlobeTileCoord coord) const;

        // 目标数组每个槽位附带的像素, 槽位被重新占用时清空
        struct SlotPixels
        {
            // 仅 retainPixels 为真的经纬度数据有值: 这块瓦片的像素, 给 sampleElevation 在 CPU 上采样
            PixelsRef pixels;
            // 墨卡托目标瓦片用到的源瓦片像素, 源槽位被淘汰后仍然有效
            std::array<PixelsRef, kMercatorMaxSourceRows> sourcePixels;
        };

        // 处理加载器交回的一块瓦片:
        //   成功 → 在 pool 里占一个槽位, 记下需要上传的像素; 槽位被占满且全部受保护时放弃这块; 返回占到的槽位(没占到是无效值);
        //   不存在或内容无效 → 记为不存在, 以后不再请求;
        //   失败(可能是暂时的) → 记一次失败, 进入退避。
        uint32_t receive(
            GlobeTileLoader::Result& result,
            GlobeTilePool& pool,
            uint32_t pinnedLevelCount,
            std::vector<GlobeTileUpload>& uploads);

        void createReprojectJobs(uint32_t jobBudget, std::vector<GlobeTileReprojectJob>& jobs);

        bool sampleMercatorSources(const SlotPixels& slotPixels, const GlobeTileCoord& target, double unitX, double mercatorV, float& elevation) const;

    private:
        uint32_t mPinnedLevelCount;
        bool mRetainPixels;

        GlobeTilePool mPool;
        std::vector<SlotPixels> mSlotPixels;

        // 仅墨卡托: 存放源瓦片的槽位池, 以及每个源槽位的像素(retainPixels 时才有值)
        std::unique_ptr<GlobeTilePool> mSourcePool;
        std::vector<PixelsRef> mSourcePixels;

        GlobeTileRequester mRequester;
    };
}
