#pragma once
#include <Core/Common/Api.h>
#include <Core/Reflection/Reflection.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace hyp
{
    inline constexpr uint32_t kMaxGlobeTileLevel = 28;
    // 最多同时叠加多少张影像: 第 0 张是底图, 其余是按顺序叠在上面的叠加层
    inline constexpr uint32_t kMaxGlobeImageryLayers = 4;
    inline constexpr uint32_t kMaxGlobeOverlayLayers = kMaxGlobeImageryLayers - 1;

    // 数据源瓦片的排列方式。地球瓦片本身始终是等经纬度的(Geodetic)。
    //   Geodetic:    和地球瓦片完全一致, 直接使用, 第 L 级对应地球瓦片的第 L 级;
    //   Web_Mercator: 网络地图常用的墨卡托瓦片, 纬度方向不均匀, 一块地球瓦片(第 L 级)要用墨卡托第 L+1 级里同一列的若干行拼出来,
    //                 需要在 GPU 上重投影(见 WebMercator.h)。
    enum class ImageryProjection : uint8_t
    {
        Geodetic,
        Web_Mercator,
    };

    enum class GlobeLayerKind : uint32_t
    {
        Imagery = 0,
        Elevation = 1,
    };

    // 高程瓦片里存高程的编码方式
    enum class ElevationEncoding : uint8_t
    {
        // RGB 三个字节编码: 米 = R × 256 + G + B / 256 - 32768
        Terrarium,
        // 米 = -10000 + (R × 65536 + G × 256 + B) × 0.1
        Mapbox_Terrain_Rgb,
        // 直接是 float 的 DEM(如 TIFF), 负值是真实的低于海平面高程
        Float32,
    };

    template <> HYP_API Type* Reflection::createType<ImageryProjection>();

    template <> HYP_API Type* Reflection::createType<GlobeLayerKind>();

    template <> HYP_API Type* Reflection::createType<ElevationEncoding>();

    // 把 RGBA8 原地改写成每像素一个 float(米), 不做钳制
    void decodeElevationPixels(ElevationEncoding encoding, std::vector<uint8_t>& rgba);

    // pixels 是 width × height 个 float。整行或整列、宽 1 到 2 个像素、与两侧偏差几十米以上的条带
    // (Terrarium 在 SRTM 拼接处出现)用两侧的行或列线性插值替换; 然后把剩下的负高程钳到 0
    void repairElevationPixels(std::vector<uint8_t>& pixels, uint32_t width, uint32_t height);

    // 高程瓦片纹理的边长, 必须跟 Shader/VertexLayout/Globe.slang 里的 kGlobeElevationTexels 一致
    inline constexpr uint32_t kGlobeElevationTileSize = 64;

    // pixels 是 width × height 个 float, 原地重采样成 outputSize × outputSize 个 float。
    // nodeCentered 为真时第 j 个输出在瓦片范围的 j / (outputSize - 1) 处, 否则在 (j + 0.5) / outputSize 处;
    // 源比输出大时做盒式滤波, 比输出小时做双线性
    void resampleElevationTile(std::vector<uint8_t>& pixels, uint32_t width, uint32_t height, uint32_t outputSize, bool nodeCentered);

    // v 从北往南增大; nodeCentered 为真时按地球网格的三角形插值(对角线连东北和西南顶点), 否则双线性
    float sampleElevationTile(std::span<const uint8_t> pixels, double u, double v, bool nodeCentered);

    struct GlobeElevationSample
    {
        float elevation = 0.0f;
        // 采样所用瓦片对应的地球瓦片级别
        uint32_t level = 0;
        bool valid = false;
    };

    // 四叉树里一块瓦片的坐标。第 L 级沿经度方向有 2^(L+1) 列、沿纬度方向有 2^L 行(第 0 级是 2×1, 各占半个地球),
    // 每深一级每块瓦片拆成 4 块。每块瓦片在经纬度上都是同样大小的正方形, 边长 180 / 2^L 度。
    // y = 0 是最北一行
    struct GlobeTileCoord
    {
        uint32_t level = 0;
        uint32_t x = 0;
        uint32_t y = 0;

        bool operator==(const GlobeTileCoord&) const = default;

        GlobeTileCoord parent() const noexcept;

        // quadrant 的 bit0 = 东侧, bit1 = 南侧
        GlobeTileCoord child(uint32_t quadrant) const noexcept;
    };

    struct GlobeTileCoordHash
    {
        size_t operator()(const GlobeTileCoord& key) const noexcept;
    };

    // 第 level 级的列数(经度方向)和行数(纬度方向)
    inline uint32_t getGlobeTileCountX(uint32_t level) noexcept
    {
        return 2u << level;
    }

    inline uint32_t getGlobeTileCountY(uint32_t level) noexcept
    {
        return 1u << level;
    }

    // 把"从北往南数"的行号翻成"从南往北数"(TMS 风格的地址用这种行号), 地址模板里的 {-y} 就是它
    inline uint32_t flipGlobeTileRow(uint32_t level, uint32_t y) noexcept
    {
        return getGlobeTileCountY(level) - 1u - y;
    }

    bool isValidGlobeTile(const GlobeTileCoord& key) noexcept;

    // 瓦片覆盖的经纬度范围, 单位是度
    struct GlobeTileRange
    {
        double westDeg;
        double eastDeg;
        double southDeg;
        double northDeg;
    };

    GlobeTileRange getGlobeTileRange(const GlobeTileCoord& key);
}
