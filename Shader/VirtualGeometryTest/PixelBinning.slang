// 按材质槽给 VBuffer 像素分桶(桶号 = 全局材质槽号), 三个入口由 BIN_STAGE 选择, 分别编成独立的
// pass shader(每个 .slang 文件只能有一个 compute 入口):
//   BIN_STAGE=0 统计: 每个桶有多少像素
//   BIN_STAGE=1 前缀和: 每个桶在像素列表里的起点 + 每桶 dispatchIndirect 的参数
//   BIN_STAGE=2 分发: 把像素坐标写进所属桶的区间, 顺带给没有几何的像素写背景色
// 统计和分发都先在线程组内用 groupshared 汇总, 每个出现的桶只做一次全局原子操作, 避免整屏像素
// 落在同一个桶时的原子操作争用。

static const uint kMaxBins = 1024u; // 与 groupshared 数组大小一致, C++ 侧 ResolvePass.cpp 必须保证不超过
static const uint kInvalidBin = 0xFFFFFFFFu;
static const uint kGroupThreadCount = 64u; // numthreads(8, 8, 1)

struct PushConstants
{
    uint binCount;
};
[[vk::push_constant]]
PushConstants kPushConstants;

#if BIN_STAGE == 0 || BIN_STAGE == 2

[[vk::binding(0, 0)]]
Texture2D<uint> VBuffer;

// 每个 cluster 的材质区间: x = 区间表起点, y = 区间数。
[[vk::binding(1, 0)]]
StructuredBuffer<uint2> ClusterMaterialInfo;

// 区间表, 每个区间 3 个 uint: 簇内三角形起点, 三角形数, 材质槽号。
[[vk::binding(2, 0)]]
StructuredBuffer<uint> MaterialRanges;

// VBuffer 位布局: ((clusterId + 1) << 8) | 簇内三角形序号, 0 表示没有几何。
uint lookupBin(uint2 pixel)
{
    const uint vis = VBuffer[pixel];
    if (vis == 0u)
        return kInvalidBin;

    const uint clusterId = (vis >> 8u) - 1u;
    const uint triangleInCluster = vis & 0xFFu;
    const uint2 info = ClusterMaterialInfo[clusterId];
    for (uint r = 0u; r < info.y; ++r)
    {
        const uint base = (info.x + r) * 3u;
        const uint start = MaterialRanges[base];
        if (triangleInCluster >= start && triangleInCluster < start + MaterialRanges[base + 1u])
            return min(MaterialRanges[base + 2u], kPushConstants.binCount - 1u);
    }
    return kInvalidBin;
}

#endif

#if BIN_STAGE == 0

[[vk::binding(3, 0)]]
RWStructuredBuffer<Atomic<uint>> BinCounts;

groupshared Atomic<uint> gHistogram[kMaxBins];

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    for (uint i = groupIndex; i < kPushConstants.binCount; i += kGroupThreadCount)
        gHistogram[i].store(0u);
    GroupMemoryBarrierWithGroupSync();

    uint width, height;
    VBuffer.GetDimensions(width, height);
    if (dispatchThreadID.x < width && dispatchThreadID.y < height)
    {
        const uint bin = lookupBin(dispatchThreadID.xy);
        if (bin != kInvalidBin)
            gHistogram[bin].add(1u);
    }
    GroupMemoryBarrierWithGroupSync();

    for (uint i = groupIndex; i < kPushConstants.binCount; i += kGroupThreadCount)
    {
        const uint count = gHistogram[i].load();
        if (count != 0u)
            BinCounts[i].add(count);
    }
}

#elif BIN_STAGE == 1

[[vk::binding(0, 0)]]
StructuredBuffer<uint> BinCounts;

[[vk::binding(1, 0)]]
RWStructuredBuffer<uint> BinOffsets;

// 每桶 4 个 uint: [groupCountX, 1, 1, 像素数], 前三个是 dispatchIndirect 读的部分。
[[vk::binding(2, 0)]]
RWStructuredBuffer<uint> IndirectArgs;

static const uint kShadeGroupThreadCount = 64u; // Resolve.slang 的 numthreads

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain()
{
    uint running = 0u;
    for (uint bin = 0u; bin < kPushConstants.binCount; ++bin)
    {
        const uint count = BinCounts[bin];
        BinOffsets[bin] = running;
        IndirectArgs[bin * 4u + 0u] = (count + kShadeGroupThreadCount - 1u) / kShadeGroupThreadCount;
        IndirectArgs[bin * 4u + 1u] = 1u;
        IndirectArgs[bin * 4u + 2u] = 1u;
        IndirectArgs[bin * 4u + 3u] = count;
        running += count;
    }
}

#elif BIN_STAGE == 2

[[vk::binding(3, 0)]]
StructuredBuffer<uint> BinOffsets;

[[vk::binding(4, 0)]]
RWStructuredBuffer<Atomic<uint>> BinCursors;

[[vk::binding(5, 0)]]
RWStructuredBuffer<uint> PixelList;

[[vk::binding(6, 0)]]
[format("rgba8")]
WTexture2D<float4> OutColor;

static const float4 kBackgroundColor = float4(0.05, 0.06, 0.08, 1.0);

groupshared Atomic<uint> gLocalCount[kMaxBins];
groupshared uint gGroupBase[kMaxBins];

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    for (uint i = groupIndex; i < kPushConstants.binCount; i += kGroupThreadCount)
        gLocalCount[i].store(0u);
    GroupMemoryBarrierWithGroupSync();

    uint width, height;
    VBuffer.GetDimensions(width, height);

    uint bin = kInvalidBin;
    uint rank = 0u;
    if (dispatchThreadID.x < width && dispatchThreadID.y < height)
    {
        bin = lookupBin(dispatchThreadID.xy);
        if (bin != kInvalidBin)
            rank = gLocalCount[bin].add(1u);
        else
            OutColor.Store(dispatchThreadID.xy, kBackgroundColor);
    }
    GroupMemoryBarrierWithGroupSync();

    for (uint i = groupIndex; i < kPushConstants.binCount; i += kGroupThreadCount)
    {
        const uint count = gLocalCount[i].load();
        if (count != 0u)
            gGroupBase[i] = BinCursors[i].add(count);
    }
    GroupMemoryBarrierWithGroupSync();

    if (bin != kInvalidBin)
        PixelList[BinOffsets[bin] + gGroupBase[bin] + rank] = dispatchThreadID.x | (dispatchThreadID.y << 16u);
}

#endif
