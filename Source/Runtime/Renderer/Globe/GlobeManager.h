#pragma once
#include <RenderBase/GpuResource/VertexLayout.h>

#include <Core/Common/RefCounted.h>
#include <Core/Geospatial/Globe/GlobeTile.h>
#include <Core/Geospatial/Globe/GlobeTileCache.h>
#include <Core/Geospatial/Globe/GlobeTileRequester.h>
#include <Core/Geospatial/Globe/GlobeTileSelector.h>
#include <Core/Geospatial/Globe/GlobeTileLoader.h>
#include <Renderer/Globe/GlobeLayer.h>
#include <Core/Math/Matrix.h>
#include <Core/Math/Vector.h>
#include <RHI/BindGroup.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>
#include <RHI/Sampler.h>
#include <RHI/Texture.h>

#include <array>
#include <bit>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace hyp
{
    class RenderBackend;

    // 一块瓦片交给着色器的全部信息(240 字节), 每帧每个视图为每块选中的瓦片生成一条, 放在一个大的 GPU 存储缓冲里。
    // 顶点着色器按"视图槽位 × kGlobeTilesPerView + 子实例下标"读取自己那一条。
    // 布局必须跟 Shader/VertexLayout/Globe.slang 里的同名结构一致
    struct GlobeTileRecord
    {
        // 瓦片中心点(椭球面, 高度 0)的世界坐标, 用 WorldCoord 的"整数格子 + 格内偏移"形式表示, 避免大坐标丢精度。
        int4 centerTile;
        float4 centerOffset;
        // 瓦片中心经度的 (sin, cos) 和纬度的 (sin, cos), 着色器用它们构造本地的东、北、上方向
        float4 trig;
        // (经度半跨度, 纬度半跨度, 卯酉圈曲率半径, 裙边深度): 前两个是弧度, 后两个是米;
        // 着色器据此在瓦片内按 (u, v) 算出椭球面上的点, 并知道网格间距有多大
        float4 span;
        // (级别, x, y, 实例下标); 实例下标用来找到地球对象的变换
        uint4 info;
        // 底图影像和高程的子区域变换 (x 缩放, y 缩放, x 偏移, y 偏移), 见 GlobeTileBinding
        float4 imageryTransform;
        float4 elevationTransform;
        // (底图影像槽位, 高程槽位); 槽位无效表示这块瓦片没有对应数据
        uint2 layers;
        float elevationExaggeration;
        float padding;
        // 四个方向(北、南、西、东)的邻居, neighborIndex 是绝对下标, kNoNeighbor 表示没有;
        // neighborLevelDelta 是邻居的级别减去自己的级别, 只会是 0 或负数。
        // 着色器靠它处理相邻瓦片级别不同造成的高程边缝: 瓦片边上的顶点, 取"共享这个点的瓦片里级别最小(最粗)且有高程数据的那些瓦片"
        // 的采样均值, 这样相邻瓦片即使级别不同, 在边上的高程也完全一致, 不会裂开。
        uint4 neighborIndex;
        int4 neighborLevelDelta;
        // 叠加影像(第 1 到 3 张)的子区域变换和槽位(x、y、z 依次对应第 1、2、3 张, w 不用)
        float4 overlayTransform[kMaxGlobeOverlayLayers];
        uint4 overlayLayers;
        // 四张影像的不透明度(x 是底图, y、z、w 是第 1、2、3 张叠加层)
        float4 imageryOpacity;
    };
    static_assert(sizeof(GlobeTileRecord) == 240);

    inline constexpr uint32_t kNoNeighbor = 0xffffffffu;

    // 一个场景里全部地球渲染的"GPU 侧总管", 由 SceneProxy 持有, 所有 GlobeRenderProxy 共用同一个。
    // 它管理:
    //   - 视图槽位: 每个视图一段瓦片记录;
    //   - 瓦片记录缓冲: 所有视图的 GlobeTileRecord;
    //   - 影像和高程两个图层(GlobeLayer): 设置数据源时创建、清除时销毁, 没有图层的位置绑定占位纹理;
    //   - 地球的顶点布局绑定组: 图层增减时重建;
    //   - 每帧的 update(推进缓存、下载规划)和 prepare(上传到 GPU)。
    class GlobeManager
    {
    public:
        // 前两个常量必须跟 Shader/VertexLayout/Globe.slang 里的对应常量一致
        // 一个视图最多画多少块瓦片(也是瓦片记录缓冲里每个视图的段长)
        static constexpr uint32_t kGlobeTilesPerView = 256;
        // 一块瓦片的网格是 63×63 个单元(64×64 个顶点), 顶点正好落在 64×64 高程纹理的纹素中心上, 采样不需要插值
        static constexpr uint32_t kGridSegments = 63;
        // 一块瓦片的索引数: 内部网格 + 四边的裙边, 每个单元两个三角形共 6 个索引
        static constexpr uint32_t kGlobeTileIndexCount = (kGridSegments * kGridSegments + 4 * kGridSegments) * 6;

        // 同一帧内能绘制地球的视图数, 与视图 ID 的取值范围无关
        static constexpr uint32_t kMaxViews = 8;
        static constexpr uint32_t kInvalidViewSlot = UINT32_MAX;

        // Globe 专用的顶点布局: 顶点不来自顶点缓冲, 而是由着色器按顶点编号和瓦片记录算出来
        static VertexLayout getVertexLayout();

        // 一块瓦片网格的索引缓冲(所有瓦片共用): 63×63 个单元的内部网格, 加上四条边向下的裙边(盖住相邻瓦片间的细缝)。
        // 顶点编号: 内部 64×64 个顶点按行排列, 之后是四条边的裙边顶点(北南西东各 64 个)。
        static std::vector<uint16_t> makeTileIndices();

        // 为一块瓦片生成瓦片记录: 算出瓦片中心的世界坐标、经纬度三角函数、
        // 半跨度、裙边深度, 并写入影像和高程的槽位和变换。邻居信息此时为空, 由 linkNeighbors 在整个视图的瓦片都生成后统一填。
        static GlobeTileRecord makeTileRecord(
            const GlobeTileCoord& key,
            const std::array<GlobeTileBinding, kMaxGlobeImageryLayers>& imagery,
            const std::array<float, kMaxGlobeImageryLayers>& imageryOpacity,
            const GlobeTileBinding& elevation,
            const double4x4& worldMatrix,
            uint32_t instanceIndex,
            float elevationExaggeration
        );

        GlobeManager(RenderBackend& renderBackend, std::span<const rhi::Buffer* const> sceneBuffers);

        ~GlobeManager();

        GlobeManager(const GlobeManager&) = delete;
        GlobeManager& operator=(const GlobeManager&) = delete;

        // 给一个视图分配(或查到已分配的)槽位; 槽位每帧在 prepare 里重置, 所以"本帧第几个来要的视图"就是第几号。
        // 超过 kMaxViews 个时返回 kInvalidViewSlot
        uint32_t acquireViewSlot(uint32_t viewId);

        // 把一个视图本帧选中的瓦片写成瓦片记录(暂存起来, 等 prepare 时一起上传), 并填好邻居信息。
        // imagery 的每一项和 elevation 为空时, 所有瓦片都没有对应图层的数据
        void setViewTiles(
            uint32_t slot,
            std::span<const GlobeTileCoord> tiles,
            const std::array<std::vector<GlobeTileBinding>, kMaxGlobeImageryLayers>& imagery,
            const std::array<float, kMaxGlobeImageryLayers>& imageryOpacity,
            std::span<const GlobeTileBinding> elevation,
            const double4x4& worldMatrix,
            uint32_t instanceIndex,
            float elevationExaggeration
        );

        // 安装(或替换)一个图层的数据源: 没有图层就创建, 有就换数据源; 传入没有 fetcher 的数据源就销毁这个图层。
        // index 是影像的第几张(0 是底图)
        void setImagerySource(uint32_t index, GlobeLayerSource source);

        void setElevationSource(GlobeLayerSource source);

        // 没有对应图层时返回空
        GlobeLayer* getImageryLayer(uint32_t index) noexcept
        {
            return mImagery[index].get();
        }

        GlobeLayer* getElevationLayer() noexcept
        {
            return mElevation.get();
        }

        GlobeTileCache* getImageryCache(uint32_t index) noexcept
        {
            return mImagery[index] ? &mImagery[index]->getCache() : nullptr;
        }

        GlobeTileCache* getElevationCache() noexcept
        {
            return mElevation ? &mElevation->getCache() : nullptr;
        }

        // 本帧其他视图已经占用的底图瓦片, 供选择器合并预算
        const GlobeTileCoordSet& getImageryOccupied() const noexcept
        {
            return mImageryOccupied;
        }

        void addImageryOccupied(std::span<const GlobeTileCoord> tiles);

        // 当前已占用的底图瓦片的指纹(与插入顺序无关), 用来判断其他视图的占用有没有变化
        uint64_t getImageryOccupiedSignature() const noexcept
        {
            return mOccupiedSignature;
        }

        // 所有图层的数据状态版本: 图层被创建、销毁、换数据源, 或任一图层的驻留集合变化, 这个值都会变
        uint64_t getDataVersion() const noexcept
        {
            uint64_t version = mLayerEpoch;
            for (const std::unique_ptr<GlobeLayer>& layer : mImagery)
            {
                if (layer)
                    version += layer->getStateVersion();
            }
            if (mElevation)
                version += mElevation->getStateVersion();
            return version;
        }

        // 所有图层都没有待处理的下载
        bool isIdle() const noexcept
        {
            for (const std::unique_ptr<GlobeLayer>& layer : mImagery)
            {
                if (layer && !layer->isIdle())
                    return false;
            }
            return !mElevation || mElevation->isIdle();
        }

        // 这个视图槽位在 GPU 缓冲里的瓦片记录是哪一次 setViewTiles 写的; 没人覆盖过就还是同一个值
        uint64_t getViewRecordsSerial(uint32_t slot) const noexcept
        {
            return mSlotSerial[slot];
        }

        // 在经纬度处查询高程(CPU 侧), 结果未乘夸张系数; 没有高程数据或没找到时对应的 sample.valid 为 false。只在渲染线程调用
        void queryElevations(std::span<const double2> lonLatDeg, std::vector<GlobeElevationSample>& samples);

        // 在本帧所有视图登记完请求之后、构建 render graph 的 pass 之前调用: 每个图层各做一遍 GlobeLayer::update, 然后清空本帧的影像占用。
        void update();

        // 把本帧的变化真正送到 GPU(录制在命令列表里): 每个图层的上传和重投影任务、所有视图的瓦片记录拷贝到瓦片记录缓冲。
        // 同时把视图槽位计数清零, 开始下一帧的分配。
        void prepare(rhi::CommandList& cmdList);

        const rhi::Buffer& getTileBuffer() const noexcept
        {
            return *mTileBuffer;
        }

        // 地球的顶点布局绑定组由本类持有: InstanceData 和索引缓冲是 SceneProxy 的缓冲, 创建时传入;
        // 瓦片记录缓冲、影像数组、采样器、高程数组是本类自己的
        const rhi::BindGroup& getBindGroup() const noexcept
        {
            return *mBindGroup;
        }

        // 地球的顶点布局绑定组里的缓冲条目: InstanceData、索引、瓦片记录。四张影像、采样器、高程这些纹理条目不在其中
        std::vector<const rhi::Buffer*> getBuffers(std::span<const rhi::Buffer* const> sceneBuffers) const;

        bool hasLayerWork() const noexcept
        {
            for (const std::unique_ptr<GlobeLayer>& layer : mImagery)
            {
                if (layer && layer->hasWork())
                    return true;
            }
            return mElevation && mElevation->hasWork();
        }

        const rhi::Sampler* getImagerySampler() const noexcept
        {
            return mImagerySampler.get();
        }

        rhi::Sampler* getImagerySampler() noexcept
        {
            return mImagerySampler.get();
        }

    private:
        void createPlaceholders();

        // 重建地球的顶点布局绑定组: 有图层的位置绑图层的目标数组, 没有的绑占位纹理; 旧的绑定组走延迟释放
        void rebuildBindGroup();

        void setLayerSource(std::unique_ptr<GlobeLayer>& layer, GlobeLayerKind kind, GlobeLayerSource source);

        static void linkNeighbors(uint32_t slot, std::span<const GlobeTileCoord> tiles, std::vector<GlobeTileRecord>& records);

        RenderBackend& mRenderBackend;
        // 创建绑定组时用的 SceneProxy 缓冲(InstanceData、索引); 图层增减时要重建绑定组, 所以存下来
        std::vector<const rhi::Buffer*> mSceneBuffers;
        TRefCountPtr<rhi::Buffer> mTileBuffer;
        TRefCountPtr<rhi::BindGroup> mBindGroup;
        std::array<std::vector<GlobeTileRecord>, kMaxViews> mPendingTiles;
        std::array<uint32_t, kMaxViews> mViewIds{};
        uint32_t mViewCount = 0;
        bool mOverflowWarned = false;

        std::array<std::unique_ptr<GlobeLayer>, kMaxGlobeImageryLayers> mImagery;
        std::unique_ptr<GlobeLayer> mElevation;
        GlobeTileCoordSet mImageryOccupied;
        uint64_t mOccupiedSignature = 0;
        uint64_t mLayerEpoch = 0;
        uint64_t mRecordsSerialCounter = 0;
        std::array<uint64_t, kMaxViews> mSlotSerial{};
        TRefCountPtr<rhi::Sampler> mImagerySampler;

        // 没有对应图层时绑定的 1 层纹理: 瓦片记录里的槽位是无效值, 着色器不会去采样它们(影像的四个位置共用一块)
        TRefCountPtr<rhi::Texture> mImageryPlaceholder;
        TRefCountPtr<rhi::TextureView> mImageryPlaceholderView;
        TRefCountPtr<rhi::Texture> mElevationPlaceholder;
        TRefCountPtr<rhi::TextureView> mElevationPlaceholderView;
        bool mPlaceholdersInitialized = false;
    };
}
