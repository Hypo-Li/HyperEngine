// 对一个材质桶里的所有像素着色: 每个材质槽 dispatchIndirect 一次(桶的像素数由 PixelBinning.slang
// 写进 IndirectArgs), 每个线程取桶像素列表里的一个像素。
//
// 重心坐标不依赖光栅化器插值, 而是对像素在齐次裁剪空间里解线性方程组得到——对像素中心和它右边、
// 下边各偏一个像素的三个点分别求解, 差值就是 UV 的屏幕空间导数, 配合 SampleGrad 选 mip, 不需要
// 相邻像素协作。

struct ViewData
{
    float4x4 worldToView;
    float4x4 viewToClip;
    // 与 ClusterVisualize.slang 共用同一份 C++ 布局(ClusterVisualizeViewData, 272 字节)。
    float4x4 prevWorldToView;
    float4x4 prevViewToClip;
    float4 viewport;
};

struct ClusterData
{
    float4 sphereBounds;
    float4 coneAxisCutoff;
    float4 parentLODBounds;
    uint vertexOffset;
    uint triangleCount;
    uint level;
    float parentLODError;
};

[[vk::binding(0, 0)]]
Texture2D<uint> VBuffer;

[[vk::binding(1, 0)]]
ConstantBuffer<ViewData> ViewDataBuffer;

// 位置流的布局见 ClusterVisualize.slang。
[[vk::binding(2, 0)]]
StructuredBuffer<uint> ClusterPositionsBuffer;

[[vk::binding(12, 0)]]
StructuredBuffer<uint> ClusterPositionOffsets;

// 每个角点 8 字节: x = 八面体法线(2 x snorm16), y = UV(2 x unorm16, 相对本簇的 UV 包围盒)。
[[vk::binding(3, 0)]]
StructuredBuffer<uint2> CornerAttributes;

[[vk::binding(4, 0)]]
StructuredBuffer<ClusterData> ClusterDataBuffer;

[[vk::binding(5, 0)]]
StructuredBuffer<uint> BinCounts;

[[vk::binding(6, 0)]]
StructuredBuffer<uint> BinOffsets;

[[vk::binding(7, 0)]]
StructuredBuffer<uint> PixelList;

[[vk::binding(8, 0)]]
Texture2D<float4> BaseColorTexture;

[[vk::binding(9, 0)]]
SamplerState BaseColorSampler;

[[vk::binding(10, 0)]]
[format("rgba8")]
WTexture2D<float4> OutColor;

// 每个 cluster 一个: xy = UV 最小值, zw = UV 范围。
[[vk::binding(11, 0)]]
StructuredBuffer<float4> ClusterUvBounds;

static const uint kDisplayModeTextured = 0u;
static const uint kDisplayModeCluster = 1u;
static const uint kDisplayModeTriangle = 2u;
static const uint kDisplayModeLODLevel = 3u;
static const uint kDisplayModeNormal = 4u;
static const uint kDisplayModeUV = 5u;

struct PushConstants
{
    uint bin;
    uint displayMode;
    uint encodeSRGB;
    uint _pad0;
    float4 baseColorFactor;
};
[[vk::push_constant]]
PushConstants kPushConstants;

// 与 Test/GSplat2/Main.cpp::stableChunkColor 同一套 hash。
float3 hashToColor(uint id)
{
    uint hash = id + 0x9e3779b9u;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;

    float hue = float(hash & 0x00ffffffu) / 16777216.0;
    float3 rgb = saturate(abs(frac(hue + float3(1.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0);
    return lerp(float3(1.0, 1.0, 1.0), rgb, 0.62) * 0.92;
}

float signNotZero(float value)
{
    return value >= 0.0 ? 1.0 : -1.0;
}

float3 decodeOctahedralNormal(uint packed)
{
    const float2 p = float2(float(asint(packed << 16u) >> 16), float(asint(packed) >> 16)) / 32767.0;
    float3 n = float3(p.x, p.y, 1.0 - abs(p.x) - abs(p.y));
    if (n.z < 0.0)
        n = float3((1.0 - abs(n.y)) * signNotZero(n.x), (1.0 - abs(n.x)) * signNotZero(n.y), n.z);
    return normalize(n);
}

float2 decodeUv(uint packed, float4 uvBounds)
{
    return uvBounds.xy + float2(float(packed & 0xFFFFu), float(packed >> 16u)) * (1.0 / 65535.0) * uvBounds.zw;
}

static const float kPositionStep = 0.005;
static const uint kPositionHeaderWords = 4u;

uint readPositionBits(uint firstWord, uint bitPosition, uint bitCount)
{
    const uint word = firstWord + (bitPosition >> 5u);
    const uint shift = bitPosition & 31u;
    uint value = ClusterPositionsBuffer[word] >> shift;
    if (shift + bitCount > 32u)
        value |= ClusterPositionsBuffer[word + 1u] << (32u - shift);
    return value & ((1u << bitCount) - 1u);
}

float3 decodeClusterPosition(uint clusterId, uint vertexInCluster)
{
    const uint header = ClusterPositionOffsets[clusterId];
    const int3 baseCell = int3(asint(ClusterPositionsBuffer[header]), asint(ClusterPositionsBuffer[header + 1u]), asint(ClusterPositionsBuffer[header + 2u]));
    const uint packedBits = ClusterPositionsBuffer[header + 3u];
    const uint3 bits = uint3(packedBits & 31u, (packedBits >> 5u) & 31u, (packedBits >> 10u) & 31u);
    const uint firstWord = header + kPositionHeaderWords;

    uint bitPosition = vertexInCluster * (bits.x + bits.y + bits.z);
    const uint cellX = readPositionBits(firstWord, bitPosition, bits.x);
    bitPosition += bits.x;
    const uint cellY = readPositionBits(firstWord, bitPosition, bits.y);
    bitPosition += bits.y;
    const uint cellZ = readPositionBits(firstWord, bitPosition, bits.z);
    return float3(baseCell + int3(cellX, cellY, cellZ)) * kPositionStep;
}

float3 encodeSRGB(float3 linearColor)
{
    const float3 low = linearColor * 12.92;
    const float3 high = 1.055 * pow(max(linearColor, float3(0.0)), float3(1.0 / 2.4)) - 0.055;
    return select(linearColor <= float3(0.0031308), low, high);
}

// 求 ndc 处的屏幕点落在三角形上的重心坐标(和为 1): 点 X = sum(b_i * X_i) 的裁剪坐标满足
// clip.xy / clip.w = ndc, 即 sum(b_i * (x_i - ndc.x * w_i)) = 0 且 sum(b_i * (y_i - ndc.y * w_i)) = 0,
// 两个方程的系数向量叉乘就是 b 的方向。
float3 solveBarycentrics(float4 clip0, float4 clip1, float4 clip2, float2 ndc)
{
    const float3 r0 = float3(clip0.x - ndc.x * clip0.w, clip1.x - ndc.x * clip1.w, clip2.x - ndc.x * clip2.w);
    const float3 r1 = float3(clip0.y - ndc.y * clip0.w, clip1.y - ndc.y * clip1.w, clip2.y - ndc.y * clip2.w);
    const float3 b = cross(r0, r1);
    const float sum = b.x + b.y + b.z;
    return b / (abs(sum) > 1e-20 ? sum : 1e-20);
}

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    const uint bin = kPushConstants.bin;
    if (dispatchThreadID.x >= BinCounts[bin])
        return;

    const uint packedPixel = PixelList[BinOffsets[bin] + dispatchThreadID.x];
    const uint2 pixel = uint2(packedPixel & 0xFFFFu, packedPixel >> 16u);

    const uint vis = VBuffer[pixel];
    const uint clusterId = (vis >> 8u) - 1u;
    const uint triangleInCluster = vis & 0xFFu;
    const ClusterData cluster = ClusterDataBuffer[clusterId];
    const uint cornerBase = cluster.vertexOffset + triangleInCluster * 3u;
    const float4 uvBounds = ClusterUvBounds[clusterId];

    float3 position[3];
    float3 normal[3];
    float2 uv[3];
    float4 clip[3];
    for (uint k = 0u; k < 3u; ++k)
    {
        position[k] = decodeClusterPosition(clusterId, triangleInCluster * 3u + k);
        const uint2 packedAttributes = CornerAttributes[cornerBase + k];
        normal[k] = decodeOctahedralNormal(packedAttributes.x);
        uv[k] = decodeUv(packedAttributes.y, uvBounds);
        clip[k] = mul(mul(float4(position[k], 1.0), ViewDataBuffer.worldToView), ViewDataBuffer.viewToClip);
    }

    uint width, height;
    VBuffer.GetDimensions(width, height);
    const float2 ndc = float2((float(pixel.x) + 0.5) / float(width) * 2.0 - 1.0, 1.0 - (float(pixel.y) + 0.5) / float(height) * 2.0);
    const float2 ndcStepX = float2(2.0 / float(width), 0.0);
    const float2 ndcStepY = float2(0.0, -2.0 / float(height));

    const float3 bary = solveBarycentrics(clip[0], clip[1], clip[2], ndc);
    const float3 baryX = solveBarycentrics(clip[0], clip[1], clip[2], ndc + ndcStepX);
    const float3 baryY = solveBarycentrics(clip[0], clip[1], clip[2], ndc + ndcStepY);

    const float2 uvCenter = bary.x * uv[0] + bary.y * uv[1] + bary.z * uv[2];
    const float2 uvDdx = (baryX.x * uv[0] + baryX.y * uv[1] + baryX.z * uv[2]) - uvCenter;
    const float2 uvDdy = (baryY.x * uv[0] + baryY.y * uv[1] + baryY.z * uv[2]) - uvCenter;

    float3 interpolatedNormal = bary.x * normal[0] + bary.y * normal[1] + bary.z * normal[2];
    if (dot(interpolatedNormal, interpolatedNormal) < 1e-12)
        interpolatedNormal = cross(position[1] - position[0], position[2] - position[0]);
    interpolatedNormal = normalize(interpolatedNormal);

    float3 color;
    if (kPushConstants.displayMode == kDisplayModeCluster)
    {
        color = hashToColor(clusterId);
    }
    else if (kPushConstants.displayMode == kDisplayModeTriangle)
    {
        color = hashToColor(cornerBase / 3u);
    }
    else if (kPushConstants.displayMode == kDisplayModeLODLevel)
    {
        color = hashToColor(cluster.level);
    }
    else if (kPushConstants.displayMode == kDisplayModeNormal)
    {
        color = interpolatedNormal * 0.5 + 0.5;
    }
    else if (kPushConstants.displayMode == kDisplayModeUV)
    {
        color = float3(frac(uvCenter), 0.5);
    }
    else
    {
        const float4 albedo = BaseColorTexture.SampleGrad(BaseColorSampler, uvCenter, uvDdx, uvDdy) * kPushConstants.baseColorFactor;

        // 头灯: 用视空间法线和视线方向的夹角着色, 只为了让法线的偏差看得出来。
        const float3 worldPosition = bary.x * position[0] + bary.y * position[1] + bary.z * position[2];
        const float3 viewPosition = mul(float4(worldPosition, 1.0), ViewDataBuffer.worldToView).xyz;
        const float3 viewNormal = normalize(mul(float4(interpolatedNormal, 0.0), ViewDataBuffer.worldToView).xyz);
        const float nDotV = abs(dot(viewNormal, normalize(-viewPosition)));
        color = albedo.rgb * (0.3 + 0.7 * nDotV);
        if (kPushConstants.encodeSRGB != 0u)
            color = encodeSRGB(color);
    }

    OutColor.Store(pixel, float4(color, 1.0));
}
