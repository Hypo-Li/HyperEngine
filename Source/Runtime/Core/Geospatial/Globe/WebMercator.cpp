#include "WebMercator.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace hyp
{
    namespace
    {
        constexpr double kDegreesToRadians = std::numbers::pi / 180.0;
        constexpr double kRowEpsilon = 1.0e-9;
    }

    // 墨卡托的纵向坐标: V = 0.5 - atanh(sin(纬度)) / (2π), 北纬 85.05 度处约为 0, 南纬 85.05 度处约为 1
    double calculateMercatorV(double latitudeDeg)
    {
        return 0.5 - std::atanh(std::sin(latitudeDeg * kDegreesToRadians)) / (2.0 * std::numbers::pi);
    }

    // 找出拼成一块地球瓦片所需的源瓦片(同一列、连续若干行)。
    // 先把瓦片的纬度范围(夹到墨卡托的有效范围内)换成墨卡托 V 的范围 [vNorth, vSouth];
    // 然后从"源比目标深一级"(levelShift = 0, 分辨率最匹配)开始, 算这个 V 范围在该级别里覆盖哪几行;
    // 行数不超过 maxRows 就采用, 否则退到更粗一级(levelShift + 1)再算, 直到行数够少。
    // 高纬度时同样的纬度范围对应更大的 V 范围(被拉伸), 所以更容易需要退到更粗的级别。
    // 目标瓦片整个在墨卡托纬度范围之外(极地)时返回 false。
    bool calculateMercatorSources(const GlobeTileCoord& globeTile, uint32_t maxRows, MercatorSources& sources)
    {
        const GlobeTileRange range = getGlobeTileRange(globeTile);
        if (range.southDeg >= kMaxMercatorLatitudeDeg || range.northDeg <= -kMaxMercatorLatitudeDeg)
            return false;

        const double vNorth = calculateMercatorV(std::min(range.northDeg, kMaxMercatorLatitudeDeg));
        const double vSouth = calculateMercatorV(std::max(range.southDeg, -kMaxMercatorLatitudeDeg));

        for (uint32_t levelShift = 0; levelShift <= globeTile.level + 1; ++levelShift)
        {
            const uint32_t level = globeTile.level + 1 - levelShift;
            const uint32_t levelRowCount = 1u << level;
            const double rowScale = static_cast<double>(levelRowCount);

            const uint32_t firstRow = std::min(static_cast<uint32_t>(std::floor(vNorth * rowScale + kRowEpsilon)), levelRowCount - 1u);
            const uint32_t endRow = std::clamp(static_cast<uint32_t>(std::ceil(vSouth * rowScale - kRowEpsilon)), firstRow + 1u, levelRowCount);
            if (endRow - firstRow <= maxRows)
            {
                sources = MercatorSources{ level, globeTile.x >> levelShift, firstRow, endRow - firstRow, levelShift };
                return true;
            }
        }
        return false;
    }

    // 为重投影着色器算常数。着色器对目标瓦片的每个像素: 由像素在瓦片里的位置得到相对瓦片中心纬度的偏移, 换成墨卡托行号,
    // 再在源瓦片里采样。这里取瓦片中心纬度做"锚点", 让着色器只需要处理小范围的偏移, 保证 float 精度够用:
    //   uOrigin / uScale: 目标瓦片在源瓦片横向的起点和比例(源更粗时一块源瓦片横向覆盖多块目标);
    //   rowAnchor: 锚点所在的行号(相对 firstRow, 小数);
    //   sinLatAnchor / cosLatAnchor: 锚点纬度的正弦和余弦; latSpan: 瓦片的纬度跨度(弧度);
    //   rowsPerMercatorUnit: 每单位墨卡托纵坐标(弧度)对应多少行。
    MercatorReprojectParams calculateMercatorReprojectParams(const GlobeTileCoord& globeTile, const MercatorSources& sources)
    {
        const GlobeTileRange range = getGlobeTileRange(globeTile);
        const double anchorLatitudeDeg = 0.5 * (range.southDeg + range.northDeg);
        const double anchorLatitudeRad = anchorLatitudeDeg * kDegreesToRadians;
        const double rowScale = static_cast<double>(1u << sources.level);
        const double columnsPerSource = static_cast<double>(1u << sources.levelShift);

        MercatorReprojectParams params;
        params.uOrigin = static_cast<float>(static_cast<double>(globeTile.x & ((1u << sources.levelShift) - 1u)) / columnsPerSource);
        params.uScale = static_cast<float>(1.0 / columnsPerSource);
        params.rowAnchor = static_cast<float>(calculateMercatorV(anchorLatitudeDeg) * rowScale - static_cast<double>(sources.firstRow));
        params.sinLatAnchor = static_cast<float>(std::sin(anchorLatitudeRad));
        params.cosLatAnchor = static_cast<float>(std::cos(anchorLatitudeRad));
        params.latSpan = static_cast<float>((range.northDeg - range.southDeg) * kDegreesToRadians);
        params.rowsPerMercatorUnit = static_cast<float>(rowScale / (2.0 * std::numbers::pi));
        return params;
    }

    uint32_t getGlobeMaxLevel(ImageryProjection projection, uint32_t sourceMaxLevel)
    {
        if (projection == ImageryProjection::Geodetic)
            return sourceMaxLevel;
        return sourceMaxLevel > 0 ? sourceMaxLevel - 1u : 0u;
    }
}
