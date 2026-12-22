#pragma once
#include <Core/Common/Api.h>
#include "GlobeTile.h"

#include <cstdint>

namespace hyp
{
    // ---- 墨卡托数据的使用方式 ----
    // 地球瓦片是"等经纬度"的: 瓦片内部纬度均匀分布。网络地图的墨卡托瓦片却是"墨卡托 V 均匀"的: 高纬度处的纬度间隔被拉伸。
    // 所以一块地球瓦片覆盖的纬度范围, 在墨卡托数据里对应的是不等高的一段: 同一列的若干行源瓦片。
    // 流程: 下载这几行源瓦片 → 上传到源数组 → GPU 重投影着色器(Shader/Globe/*Reproject.slang)按纬度逐像素换算成墨卡托 V、
    // 在源瓦片里采样 → 写成一块等经纬度的目标瓦片。之后目标瓦片和经纬度数据的使用完全一样。
    // 本文件提供的是 CPU 侧的换算: 找出需要哪几行源瓦片, 以及传给着色器的参数。

    // 一块目标瓦片最多用几行源瓦片; 需要更多行时改用更粗的级别
    inline constexpr uint32_t kMercatorMaxSourceRows = 8;
    // 墨卡托数据覆盖的最大纬度(度), 再往极点就是无穷远, 数据里没有
    inline constexpr double kMaxMercatorLatitudeDeg = 85.0511287798066;

    // 北端为 0, 南端为 1
    HYP_API double calculateMercatorV(double latitudeDeg);

    // 一块目标瓦片所需的源瓦片: 同一列、第 firstRow 行起连续 rowCount 行。
    // 源级别 = 目标级别 + 1 - levelShift, 源列号 = 目标列号 >> levelShift
    // (levelShift 为 0 时源比目标深一级、分辨率匹配; 需要的行数超过 kMercatorMaxSourceRows 时逐级放粗, levelShift 加一)
    struct MercatorSources
    {
        uint32_t level;
        uint32_t column;
        uint32_t firstRow;
        uint32_t rowCount;
        uint32_t levelShift;
    };

    // 传给重投影着色器的参数: 目标瓦片里的像素 → 源瓦片里的位置所需的几个常数。
    // uOrigin / uScale: 目标瓦片在源瓦片(可能更粗, 覆盖多个目标)横向的起点和范围;
    // rowAnchor / sinLatAnchor / cosLatAnchor / latSpan / rowsPerMercatorUnit: 以瓦片中心纬度为锚点, 把像素的纬度偏移换算成源行号。
    // rowAnchor 相对 firstRow, 深层级下 float 才够精度
    struct MercatorReprojectParams
    {
        float uOrigin;
        float uScale;
        float rowAnchor;
        float sinLatAnchor;
        float cosLatAnchor;
        float latSpan;
        float rowsPerMercatorUnit;
    };

    // 目标瓦片完全落在 Web 墨卡托纬度范围之外, 或行数超过 maxRows 时返回 false
    HYP_API bool calculateMercatorSources(const GlobeTileCoord& globeTile, uint32_t maxRows, MercatorSources& sources);

    HYP_API MercatorReprojectParams calculateMercatorReprojectParams(const GlobeTileCoord& globeTile, const MercatorSources& sources);

    // 地球瓦片的最大级别: 经纬度数据与源数据集相同; 墨卡托数据比源数据集少一级(目标取源的下一级)
    HYP_API uint32_t getGlobeMaxLevel(ImageryProjection projection, uint32_t sourceMaxLevel);
}
