#pragma once
#include <Renderer/Proxy/Drawable/DrawableProxy.h>
#include <Renderer/Globe/GlobeManager.h>

#include <Core/Geospatial/Globe/GlobeTileSelector.h>
#include <RenderBase/Proxy/ProxyHandle.h>

#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace hyp
{
    class GeometryProxy;
    class MaterialProxy;

    // ============================== Globe 渲染整体流程 ==============================
    //
    // 地球被切成四叉树瓦片, 一块瓦片用 GlobeTileCoord(level, x, y)表示: 第 0 级是 2×1 块, 每深一级每块拆成 4 块,
    // y = 0 是最北一行。整个地球用一次 draw call 画出: 每块瓦片是一个 63×63 的网格实例(外加四周的裙边),
    // 顶点着色器(Shader/VertexLayout/Globe.slang)按"瓦片记录"(GlobeTileRecord)算出顶点位置、采样高程和影像。
    //
    // 数据来源与存放:
    //   影像和高程是两个相互独立的"图层", GlobeManager 里各有一个 LayerSet, 内容是
    //   数据源(TileSource, 描述去哪取) → GlobeTileLoader(工作线程下载和解码) → GlobeTileCache(槽位簿记) → GPU 纹理数组。
    //   纹理数组的每一层(称为槽位 slot)放一块瓦片, 缓存只负责"哪个槽位放的是哪块瓦片、什么时候可以被淘汰"。
    //
    // 每帧的数据流向:
    //   1. getDrawItems(本类, 每个视图调用一次):
    //        a. GlobeTileSelector 按屏幕误差遍历四叉树, 选出要画的瓦片 selection.tiles;
    //        b. GlobeTileCache::bind 为每块瓦片找到可用的槽位: 自己的数据还没到, 就退而用最近的已驻留祖先
    //           (只画祖先的一个子区域), 结果是 GlobeTileBinding(槽位 + 子区域变换 + 级别差);
    //        c. bind 同时把"想要这块瓦片自己的数据"登记成请求(被后代顶替的瓦片用 want 登记);
    //        d. GlobeManager::setViewTiles 把每块瓦片写成一条 GlobeTileRecord, 同时填好东南西北四个邻居的下标和级别差(用于消除高程边缝)。
    //   2. SceneProxy 在本帧所有视图的 getDrawItems 之后、构建 render graph 之前调用 GlobeManager::update:
    //      每个图层里 GlobeTileRequester 把登记的请求排序成下载清单交给 GlobeTileLoader, GlobeTileCache 收取已完成的下载。
    //   3. GlobeManager::prepare 把新到的瓦片上传到纹理数组, 把瓦片记录上传到 GPU 缓冲;
    //      GlobeImageryPass 在 render graph 里为发生变化的层生成 mip, 墨卡托数据还要先重投影成经纬度瓦片。
    //   4. 绘制: 着色器按 DrawItem 的 instanceIndex(视图槽位)和子实例下标读取瓦片记录, 再采样纹理数组。
    //
    // 本类是上述流程在渲染线程的入口, 每个 GlobeRenderer 组件对应一个; 它自己不持有任何 GPU 资源,
    // 瓦片记录、纹理数组和缓存都在 SceneProxy 里共享的 GlobeManager 中。
    class GlobeRenderProxy : public DrawableProxy
    {
    public:
        struct Desc
        {
            DrawableProxy::Desc drawable;
            MaterialProxy* material = nullptr;
            GeometryProxy* geometry = nullptr;
            // 四叉树遍历的参数(屏幕误差、最大级别、最多瓦片数等)
            GlobeTileSelectorSettings selector;
            // 影像: 第 0 张是底图, 其余是按顺序叠在上面的叠加层; fetcher 为空的位置没有这张影像
            std::array<GlobeLayerSource, kMaxGlobeImageryLayers> imagery;
            // 每张影像的不透明度(下标同 imagery)
            std::array<float, kMaxGlobeImageryLayers> imageryOpacity = { 1.0f, 1.0f, 1.0f, 1.0f };
            GlobeLayerSource elevation;
            // 高程乘以这个系数再用来位移顶点; 允许负值(地形上下颠倒)
            float elevationExaggeration = 1.0f;
        };

        GlobeRenderProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~GlobeRenderProxy() noexcept override;

        void setMaterial(MaterialProxy* material) noexcept;

        void setWorldMatrix(const double4x4& worldMatrix) noexcept;

        void setSelectorSettings(const GlobeTileSelectorSettings& settings) noexcept
        {
            mSettings = settings;
        }

        // index 是影像的第几张(0 是底图)
        void setImagery(uint32_t index, GlobeLayerSource source);

        // index 是影像的第几张(0 是底图)
        void setImageryOpacity(uint32_t index, float opacity) noexcept
        {
            mImageryOpacity[index] = opacity;
        }

        void setElevation(GlobeLayerSource source);

        void setElevationExaggeration(float elevationExaggeration) noexcept
        {
            mElevationExaggeration = elevationExaggeration;
        }

        // 返回的高程已乘以地形夸张系数, 与画面上的地面一致
        void queryElevations(std::span<const double2> lonLatDeg, std::vector<GlobeElevationSample>& samples);

        std::span<const DrawItem> getDrawItems(const SceneView& view) const noexcept override;

    private:
        // 每个视图一份: 同一帧里编辑器视口、预览窗口等看到的瓦片各不相同, 而选择器自己带着跨帧状态
        // (瓦片包围球缓存、预算退避系数), 所以不能共用。下标是 GlobeManager::acquireViewSlot 分配的视图槽位。
        struct ViewState
        {
            // 选择结果依赖的全部输入。下一帧这些输入完全相同、并且没有待处理的下载时, 直接沿用上一帧的选择、绑定和瓦片记录
            struct Fingerprint
            {
                double3 cameraPosition;
                float3x3 worldToViewRotation;
                float4x4 viewToClip;
                float4 viewport;
                double4x4 worldMatrix;
                GlobeTileSelectorSettings settings;
                float elevationExaggeration;
                std::array<float, kMaxGlobeImageryLayers> imageryOpacity;
                uint32_t instanceIndex;
                uint64_t dataVersion;
                uint64_t occupiedSignature;

                bool operator==(const Fingerprint&) const = default;
            };

            Fingerprint fingerprint;
            bool fingerprintValid = false;
            // 瓦片记录在 GPU 缓冲里的版本, 见 GlobeManager::getViewRecordsSerial
            uint64_t recordsSerial = 0;

            GlobeTileSelector selector;
            // 本帧选中的瓦片: tiles 是要画的, awaitedTiles 是"自己没画、被后代顶替"的, occupiedTiles 用于影像槽位预算
            GlobeTileSelection selection;
            // 与 selection.tiles 一一对应(第 i 个元素属于第 i 块瓦片): 这块瓦片的影像、高程各自该用哪个槽位和子区域
            std::array<std::vector<GlobeTileBinding>, kMaxGlobeImageryLayers> imagery;
            std::vector<GlobeTileBinding> elevation;
            DrawItem drawItem;
        };

        GlobeManager& mGlobeManager;
        MaterialProxy* mMaterial;
        GeometryProxy* mGeometry;
        GlobeTileSelectorSettings mSettings;
        float mElevationExaggeration;
        std::array<float, kMaxGlobeImageryLayers> mImageryOpacity;
        double4x4 mWorldMatrix;
        // getDrawItems 是 const 的, 但选择结果要存进来供返回的 DrawItem 在本帧内引用, 所以是 mutable
        mutable std::array<ViewState, GlobeManager::kMaxViews> mViewStates;
    };

    template <>
    struct TProxyTraits<ProxyType::Globe_Render>
    {
        using Proxy = GlobeRenderProxy;
    };
}
