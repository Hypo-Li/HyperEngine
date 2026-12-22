#include "GlobeTile.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>

namespace hyp
{
    template <> Type* Reflection::createType<ImageryProjection>()
    {
        auto e = new TEnumeration<ImageryProjection>("ImageryProjection");
        e->addValue("Geodetic", ImageryProjection::Geodetic);
        e->addValue("Web Mercator", ImageryProjection::Web_Mercator);
        return e;
    }

    template <> Type* Reflection::createType<GlobeLayerKind>()
    {
        auto e = new TEnumeration<GlobeLayerKind>("GlobeLayerKind");
        e->addValue("Imagery", GlobeLayerKind::Imagery);
        e->addValue("Elevation", GlobeLayerKind::Elevation);
        return e;
    }

    template <> Type* Reflection::createType<ElevationEncoding>()
    {
        auto e = new TEnumeration<ElevationEncoding>("ElevationEncoding");
        e->addValue("Terrarium", ElevationEncoding::Terrarium);
        e->addValue("Mapbox Terrain Rgb", ElevationEncoding::Mapbox_Terrain_Rgb);
        e->addValue("Float32", ElevationEncoding::Float32);
        return e;
    }

    namespace
    {
        struct AxisTap
        {
            uint32_t index;
            float weight;
        };

        // 一维重采样的权重表: 对每个输出位置 j, 列出它要读取的源像素下标和权重(权重和为 1)。
        // 输出位置的定义由 nodeCentered 决定: 为真时第 j 个输出落在瓦片范围的 j / (outputSize - 1) 处, 即首尾两个输出正好落在瓦片边缘
        // (网格节点对齐); 否则落在 (j + 0.5) / outputSize 处(像素中心对齐)。
        // 源比输出大(footprint > 1, 即一个输出覆盖多个源像素)时做盒式平均, 权重是各源像素与覆盖范围的重叠长度;
        // 源比输出小时做线性插值(最多两个像素)。
        std::vector<std::vector<AxisTap>> buildAxisTaps(uint32_t sourceSize, uint32_t outputSize, bool nodeCentered)
        {
            std::vector<std::vector<AxisTap>> taps(outputSize);
            const double source = static_cast<double>(sourceSize);
            const double footprint = nodeCentered && outputSize > 1
                ? source / static_cast<double>(outputSize - 1)
                : source / static_cast<double>(outputSize);

            for (uint32_t j = 0; j < outputSize; ++j)
            {
                const double u = nodeCentered
                    ? (outputSize > 1 ? static_cast<double>(j) / static_cast<double>(outputSize - 1) : 0.5)
                    : (static_cast<double>(j) + 0.5) / static_cast<double>(outputSize);
                const double center = u * source;

                if (footprint <= 1.0)
                {
                    const double x = std::clamp(center - 0.5, 0.0, source - 1.0);
                    const uint32_t first = static_cast<uint32_t>(std::floor(x));
                    const uint32_t second = std::min(first + 1, sourceSize - 1);
                    const float fraction = static_cast<float>(x - static_cast<double>(first));
                    taps[j].push_back({ first, 1.0f - fraction });
                    if (second != first && fraction > 0.0f)
                        taps[j].push_back({ second, fraction });
                    continue;
                }

                const double low = std::max(center - 0.5 * footprint, 0.0);
                const double high = std::min(center + 0.5 * footprint, source);
                const uint32_t first = static_cast<uint32_t>(std::floor(low));
                const uint32_t last = std::min(static_cast<uint32_t>(std::ceil(high)), sourceSize) - 1;
                double total = 0.0;
                for (uint32_t i = first; i <= last; ++i)
                {
                    const double overlap = std::min(high, static_cast<double>(i) + 1.0) - std::max(low, static_cast<double>(i));
                    if (overlap > 0.0)
                    {
                        taps[j].push_back({ i, static_cast<float>(overlap) });
                        total += overlap;
                    }
                }
                for (AxisTap& tap : taps[j])
                    tap.weight = static_cast<float>(static_cast<double>(tap.weight) / total);
            }
            return taps;
        }
    }

    // ---- Terrarium 拼缝修复 ----
    // Terrarium 高程瓦片来自多份 SRTM 数据拼接, 拼接处会出现整行或整列的错误条带(宽 1 到 2 个像素, 比两侧高或低几十到几千米),
    // 在三维地球上就是一道笔直的深沟或高墙。下面的算法在一块瓦片里找出这种条带并用两侧的行/列线性插值替换:
    //   ① 预筛: 把每行(每列)的高程求和, 条带所在行的总和与两侧行的平均相差很大, 这一步只用 O(行数 + 列数) 次比较就能排除绝大多数候选;
    //   ② 验证: 对预筛通过的候选逐元素算与两侧均值的偏差, 要求至少一半的元素偏差超过阈值且同号, 偏差的中位数也超过阈值
    //      (天然的陡坡通常只有局部偏差, 过不了"一半以上"这一关);
    //   ③ 每轮只修复得分最高的一条, 最多反复 kMaxSeamStripeCount 轮, 找不到就结束。
    namespace
    {
        // 条带与两侧的偏差至少多少米才算拼缝
        constexpr float kSeamMinDeviationMeters = 50.0f;
        // 预筛的阈值是 kSeamMinDeviationMeters 的这个比例, 放宽一些以免漏掉候选(验证阶段才是严格判断)
        constexpr float kSeamPrefilterFraction = 0.25f;
        // 条带最宽几个像素
        constexpr uint32_t kMaxSeamWidth = 2;
        // 一块瓦片里最多修复几条
        constexpr uint32_t kMaxSeamStripeCount = 16;

        // 验证一个候选条带: start 是条带第一行(列)的下标, 返回是否确认是拼缝, outScore 是偏差的中位数(带符号)。
        // lineStride 是相邻线(行或列)起点的间距, elementStride 是一条线上相邻元素的间距
        bool scoreSeamStripe(
            const float* data, uint32_t lineLength, size_t lineStride, size_t elementStride,
            uint32_t start, uint32_t stripeWidth, std::vector<float>& deviations, float& outScore)
        {
            const float* before = data + (start - 1) * lineStride;
            const float* after = data + (start + stripeWidth) * lineStride;
            uint32_t positive = 0;
            uint32_t negative = 0;
            for (uint32_t i = 0; i < lineLength; ++i)
            {
                float stripe = 0.0f;
                for (uint32_t k = 0; k < stripeWidth; ++k)
                    stripe += data[(start + k) * lineStride + i * elementStride];
                const float deviation = stripe / static_cast<float>(stripeWidth) - 0.5f * (before[i * elementStride] + after[i * elementStride]);
                deviations[i] = deviation;
                positive += deviation >= kSeamMinDeviationMeters;
                negative += deviation <= -kSeamMinDeviationMeters;
            }
            if (positive * 2 < lineLength && negative * 2 < lineLength)
                return false;

            const auto middle = deviations.begin() + lineLength / 2;
            std::nth_element(deviations.begin(), middle, deviations.begin() + lineLength);
            outScore = *middle;
            return std::abs(outScore) >= kSeamMinDeviationMeters;
        }

        // 用条带两侧的线做线性插值替换条带内的每一线(宽 2 的条带, 两线分别取 1/3 和 2/3 处的值)
        void interpolateSeamStripe(
            float* data, uint32_t lineLength, size_t lineStride, size_t elementStride, uint32_t start, uint32_t stripeWidth)
        {
            const float* before = data + (start - 1) * lineStride;
            const float* after = data + (start + stripeWidth) * lineStride;
            for (uint32_t k = 0; k < stripeWidth; ++k)
            {
                const float t = static_cast<float>(k + 1) / static_cast<float>(stripeWidth + 1);
                float* line = data + (start + k) * lineStride;
                for (uint32_t i = 0; i < lineLength; ++i)
                    line[i * elementStride] = before[i * elementStride] + t * (after[i * elementStride] - before[i * elementStride]);
            }
        }

        void repairElevationSeams(float* data, uint32_t width, uint32_t height)
        {
            if (width < kMaxSeamWidth + 2 || height < kMaxSeamWidth + 2)
                return;

            std::vector<float> rowSums(height);
            std::vector<float> columnSums(width);
            std::vector<float> deviations(std::max(width, height));
            for (uint32_t peel = 0; peel < kMaxSeamStripeCount; ++peel)
            {
                std::fill(columnSums.begin(), columnSums.end(), 0.0f);
                for (uint32_t y = 0; y < height; ++y)
                {
                    const float* row = data + static_cast<size_t>(y) * width;
                    float rowSum = 0.0f;
                    for (uint32_t x = 0; x < width; ++x)
                    {
                        rowSum += row[x];
                        columnSums[x] += row[x];
                    }
                    rowSums[y] = rowSum;
                }

                bool found = false;
                float bestScore = 0.0f;
                bool bestIsRow = true;
                uint32_t bestStart = 0;
                uint32_t bestWidth = 0;
                for (int pass = 0; pass < 2; ++pass)
                {
                    const bool isRow = pass == 0;
                    const std::vector<float>& sums = isRow ? rowSums : columnSums;
                    const uint32_t lineCount = isRow ? height : width;
                    const uint32_t lineLength = isRow ? width : height;
                    const size_t lineStride = isRow ? width : 1;
                    const size_t elementStride = isRow ? 1 : width;
                    for (uint32_t stripeWidth = 1; stripeWidth <= kMaxSeamWidth; ++stripeWidth)
                    {
                        for (uint32_t start = 1; start + stripeWidth < lineCount; ++start)
                        {
                            float stripeSum = 0.0f;
                            for (uint32_t k = 0; k < stripeWidth; ++k)
                                stripeSum += sums[start + k];
                            const float meanDeviation =
                                (stripeSum / static_cast<float>(stripeWidth) - 0.5f * (sums[start - 1] + sums[start + stripeWidth])) / static_cast<float>(lineLength);
                            if (std::abs(meanDeviation) < kSeamMinDeviationMeters * kSeamPrefilterFraction)
                                continue;

                            float score;
                            if (scoreSeamStripe(data, lineLength, lineStride, elementStride, start, stripeWidth, deviations, score)
                                && (!found || std::abs(score) > std::abs(bestScore)))
                            {
                                found = true;
                                bestScore = score;
                                bestIsRow = isRow;
                                bestStart = start;
                                bestWidth = stripeWidth;
                            }
                        }
                    }
                }
                if (!found)
                    return;

                interpolateSeamStripe(
                    data, bestIsRow ? width : height, bestIsRow ? width : 1, bestIsRow ? 1 : width, bestStart, bestWidth);
            }
        }
    }

    // 把任意尺寸的高程瓦片重采样成 outputSize × outputSize(固定 64×64, 与着色器和网格节点对齐)。
    // 可分离滤波: 先沿横向把每一行缩成 outputSize 个, 再沿纵向缩成 outputSize 行, 权重由 buildAxisTaps 给出。
    void resampleElevationTile(std::vector<uint8_t>& pixels, uint32_t width, uint32_t height, uint32_t outputSize, bool nodeCentered)
    {
        assert(pixels.size() == static_cast<size_t>(width) * height * sizeof(float));
        if (width == 0 || height == 0 || outputSize == 0 || pixels.size() != static_cast<size_t>(width) * height * sizeof(float))
            return;

        std::vector<float> source(static_cast<size_t>(width) * height);
        std::memcpy(source.data(), pixels.data(), pixels.size());

        const auto columnTaps = buildAxisTaps(width, outputSize, nodeCentered);
        const auto rowTaps = buildAxisTaps(height, outputSize, nodeCentered);

        std::vector<float> horizontal(static_cast<size_t>(outputSize) * height);
        for (uint32_t y = 0; y < height; ++y)
        {
            for (uint32_t j = 0; j < outputSize; ++j)
            {
                float sum = 0.0f;
                for (const AxisTap& tap : columnTaps[j])
                    sum += tap.weight * source[static_cast<size_t>(y) * width + tap.index];
                horizontal[static_cast<size_t>(y) * outputSize + j] = sum;
            }
        }

        std::vector<float> output(static_cast<size_t>(outputSize) * outputSize);
        for (uint32_t i = 0; i < outputSize; ++i)
        {
            for (uint32_t j = 0; j < outputSize; ++j)
            {
                float sum = 0.0f;
                for (const AxisTap& tap : rowTaps[i])
                    sum += tap.weight * horizontal[static_cast<size_t>(tap.index) * outputSize + j];
                output[static_cast<size_t>(i) * outputSize + j] = sum;
            }
        }

        pixels.resize(output.size() * sizeof(float));
        std::memcpy(pixels.data(), output.data(), pixels.size());
    }

    // 在 64×64 高程瓦片上取 (u, v)(0 到 1, v 从北往南)处的高程, 用于 CPU 侧高程查询。
    // 必须和着色器里顶点采样高程的方式一致, 否则相机碰撞会和画面上的地面对不上:
    //   节点对齐(经纬度数据): 网格顶点就在像素上, 每个网格单元被一条西南到东北的对角线分成两个三角形, 在三角形上线性插值;
    //   像素中心对齐(墨卡托数据): 普通的双线性插值。
    float sampleElevationTile(std::span<const uint8_t> pixels, double u, double v, bool nodeCentered)
    {
        constexpr uint32_t kSize = kGlobeElevationTileSize;
        assert(pixels.size() == static_cast<size_t>(kSize) * kSize * sizeof(float));

        const double scale = nodeCentered ? static_cast<double>(kSize - 1) : static_cast<double>(kSize);
        const double offset = nodeCentered ? 0.0 : -0.5;
        const double x = std::clamp(u * scale + offset, 0.0, static_cast<double>(kSize - 1));
        const double y = std::clamp(v * scale + offset, 0.0, static_cast<double>(kSize - 1));

        const uint32_t x0 = static_cast<uint32_t>(x);
        const uint32_t y0 = static_cast<uint32_t>(y);
        const uint32_t x1 = std::min(x0 + 1, kSize - 1);
        const uint32_t y1 = std::min(y0 + 1, kSize - 1);
        const float fractionX = static_cast<float>(x - x0);
        const float fractionY = static_cast<float>(y - y0);

        auto read = [&](uint32_t column, uint32_t row)
        {
            float value;
            std::memcpy(&value, pixels.data() + (static_cast<size_t>(row) * kSize + column) * sizeof(float), sizeof(float));
            return value;
        };

        if (nodeCentered)
        {
            const float northWest = read(x0, y0);
            const float northEast = read(x1, y0);
            const float southWest = read(x0, y1);
            const float southEast = read(x1, y1);
            if (fractionX + fractionY <= 1.0f)
                return northWest + fractionX * (northEast - northWest) + fractionY * (southWest - northWest);
            return southEast + (1.0f - fractionX) * (southWest - southEast) + (1.0f - fractionY) * (northEast - southEast);
        }

        const float top = read(x0, y0) * (1.0f - fractionX) + read(x1, y0) * fractionX;
        const float bottom = read(x0, y1) * (1.0f - fractionX) + read(x1, y1) * fractionX;
        return top * (1.0f - fractionY) + bottom * fractionY;
    }

    // 把 RGBA8 的每个像素原地改写成一个 float(米), 公式由编码决定:
    //   Terrarium:        米 = R × 256 + G + B / 256 - 32768
    //   Mapbox Terrain-RGB: 米 = -10000 + (R × 65536 + G × 256 + B) × 0.1
    void decodeElevationPixels(ElevationEncoding encoding, std::vector<uint8_t>& rgba)
    {
        const size_t pixelCount = rgba.size() / 4;
        for (size_t i = 0; i < pixelCount; ++i)
        {
            uint8_t* pixel = rgba.data() + i * 4;
            const float red = pixel[0];
            const float green = pixel[1];
            const float blue = pixel[2];

            float meters;
            switch (encoding)
            {
            case ElevationEncoding::Terrarium:
                meters = red * 256.0f + green + blue / 256.0f - 32768.0f;
                break;
            default:
                meters = -10000.0f + (red * 65536.0f + green * 256.0f + blue) * 0.1f;
                break;
            }
            std::memcpy(pixel, &meters, sizeof(float));
        }
    }

    void repairElevationPixels(std::vector<uint8_t>& pixels, uint32_t width, uint32_t height)
    {
        assert(pixels.size() == static_cast<size_t>(width) * height * sizeof(float));
        if (width == 0 || height == 0 || pixels.size() != static_cast<size_t>(width) * height * sizeof(float))
            return;

        std::vector<float> values(static_cast<size_t>(width) * height);
        std::memcpy(values.data(), pixels.data(), pixels.size());

        repairElevationSeams(values.data(), width, height);

        for (float& value : values)
            value = std::max(value, 0.0f);
        std::memcpy(pixels.data(), values.data(), pixels.size());
    }

    // 四叉树的父子关系: 父瓦片的坐标是子瓦片的坐标右移一位; 第 i 个子瓦片的 quadrant 位 0 表示东西(0 西 1 东), 位 1 表示南北(0 北 1 南)
    GlobeTileCoord GlobeTileCoord::parent() const noexcept
    {
        assert(level > 0);
        return GlobeTileCoord{ level - 1u, x >> 1, y >> 1 };
    }

    GlobeTileCoord GlobeTileCoord::child(uint32_t quadrant) const noexcept
    {
        return GlobeTileCoord{ level + 1u, (x << 1) | (quadrant & 1u), (y << 1) | ((quadrant >> 1) & 1u) };
    }

    size_t GlobeTileCoordHash::operator()(const GlobeTileCoord& key) const noexcept
    {
        uint64_t packed = (static_cast<uint64_t>(key.level) << 58) ^ (static_cast<uint64_t>(key.x) << 29) ^ static_cast<uint64_t>(key.y);
        packed ^= packed >> 33;
        packed *= 0xff51afd7ed558ccdULL;
        packed ^= packed >> 33;
        return static_cast<size_t>(packed);
    }

    bool isValidGlobeTile(const GlobeTileCoord& key) noexcept
    {
        return key.level <= kMaxGlobeTileLevel
            && key.x < getGlobeTileCountX(key.level)
            && key.y < getGlobeTileCountY(key.level);
    }

    // 瓦片覆盖的经纬度范围(度)。第 L 级把经度 360 度分成 2^(L+1) 份, 纬度 180 度分成 2^L 份, 所以每块瓦片在经纬度上都是边长
    // 180 / 2^L 度的正方形; x 从 -180 度(西)往东数, y 从 90 度(北)往南数。
    GlobeTileRange getGlobeTileRange(const GlobeTileCoord& key)
    {
        assert(isValidGlobeTile(key));
        const double step = 180.0 / static_cast<double>(1u << key.level);

        GlobeTileRange range;
        range.westDeg = key.x * step - 180.0;
        range.eastDeg = (key.x + 1u) * step - 180.0;
        range.northDeg = 90.0 - key.y * step;
        range.southDeg = 90.0 - (key.y + 1u) * step;
        return range;
    }
}
