// GSplat2 的剔除 pass。与生产版本(Shader/GSplat/Culling.slang)共享同一套 wave-ballot
// 紧凑压缩算法, 区别在于 splat 数据不是按 [0,splatCount) 紧密排列的 —— GSplat2 用
// ChunkAllocator 管理 splat data buffer, 存活的 chunk 分散在各自的物理偏移上、中间可能有
// 空洞。这里改成按"逻辑 splat 下标"(0..活跃 splat 总数)在 chunk 描述表里二分查找所属
// chunk, 再用 chunk.offset + (逻辑下标 - chunk.prefixSum) 换算出 buffer 里的真实物理下标。
//
// 单个静态世界空间场景, 没有 instance 变换, 所以不需要 InstanceData 间接查表。

struct ViewData
{
    float4x4 worldToView;
    float4x4 viewToClip;
    float4 resolution; // x=width, y=height, z=1/width, w=1/height
};
[[vk::binding(0, 0)]]
ConstantBuffer<ViewData> ViewDataBuffer;

struct GPUSplatData
{
    float3 position;
    float padding;
    uint3 sigma;
    uint color;
};
[[vk::binding(1, 0)]]
StructuredBuffer<GPUSplatData> GPUSplatDataBuffer;

// 与 LodManager::ChunkDesc 逐字段对应(12 字节, 无 padding)
struct ChunkDesc
{
    uint offset;
    uint count;
    uint prefixSum;
};
[[vk::binding(2, 0)]]
StructuredBuffer<ChunkDesc> ChunkDescBuffer;

[[vk::binding(3, 0)]]
RWStructuredBuffer<uint> VisibleSplatIndexBuffer;

struct DrawIndirectCommand
{
    uint vertexCount;
    uint instanceCount;
    uint firstVertex;
    uint firstInstance;
};
struct DrawIndirectCommandAtomic
{
    uint vertexCount;
    Atomic<uint> instanceCount;
    uint firstVertex;
    uint firstInstance;
};
[[vk::binding(4, 0)]]
RWStructuredBuffer<DrawIndirectCommandAtomic> DrawIndirectCommandBuffer;

[[vk::binding(5, 0)]]
RWStructuredBuffer<uint> VisibleSplatDistanceBuffer;

struct PushConstants
{
    uint splatCount; // 所有存活 chunk 的 splat 总数, 即本次 dispatch 的逻辑下标上限
    uint chunkCount;
};
[[vk::push_constant]]
PushConstants gPushConstants;

#define GROUP_THREAD_COUNT 256
#define MIN_WAVE_LANE_COUNT 32
#define MAX_GROUP_WAVE_COUNT (GROUP_THREAD_COUNT / MIN_WAVE_LANE_COUNT)

groupshared uint gWaveCount[MAX_GROUP_WAVE_COUNT];
groupshared uint gWaveOffset[MAX_GROUP_WAVE_COUNT];
groupshared uint gGroupBaseOffset;

// 在 ChunkDescBuffer 里二分查找 prefixSum <= logicalIndex 的最后一个 chunk。
// chunkCount 通常只有几百, 但 chunk 数量与 GPU 每帧要处理的 splat 数量无关, 二分查找
// 让每个线程的开销是 O(log chunkCount) 而不是 O(chunkCount)。
uint resolveChunkIndex(uint logicalIndex, uint chunkCount)
{
    uint lo = 0;
    uint hi = chunkCount - 1;
    while (lo < hi)
    {
        uint mid = (lo + hi + 1) / 2;
        if (ChunkDescBuffer[mid].prefixSum <= logicalIndex)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

bool isSplatVisible(uint logicalIndex, in ViewData viewData, out float distance, out uint physicalIndex)
{
    distance = -1.0;
    physicalIndex = 0;

    if (logicalIndex >= gPushConstants.splatCount || gPushConstants.chunkCount == 0)
        return false;

    const uint chunkIndex = resolveChunkIndex(logicalIndex, gPushConstants.chunkCount);
    const ChunkDesc chunk = ChunkDescBuffer[chunkIndex];
    physicalIndex = chunk.offset + (logicalIndex - chunk.prefixSum);

    const GPUSplatData splatData = GPUSplatDataBuffer[physicalIndex];
    const float4 viewSpace = mul(float4(splatData.position, 1), viewData.worldToView);
    const float4 clipSpace = mul(viewSpace, viewData.viewToClip);
    if (any(abs(clipSpace.xyz) > clipSpace.w))
        return false;

    distance = -viewSpace.z;
    if (distance < 0.0)
        return false;

    return true;
}

// 计算 uint4 ballot 中 [0 .. laneIndex-1] 的可见数量
uint prefixFromBallot(uint4 ballot, uint laneIndex)
{
    uint prefix = 0;
    const uint wordIndex = laneIndex / 32;
    const uint bitIndex = laneIndex % 32;

    for (uint w = 0; w < wordIndex; ++w)
        prefix += countbits(ballot[w]);

    const uint mask = (1u << bitIndex) - 1u;
    prefix += countbits(ballot[wordIndex] & mask);

    return prefix;
}

uint countBallot(uint4 ballot)
{
    return countbits(ballot.x) +
           countbits(ballot.y) +
           countbits(ballot.z) +
           countbits(ballot.w);
}

[shader("compute")]
[numthreads(GROUP_THREAD_COUNT, 1, 1)]
void ComputeMain(uint3 globalID : SV_DispatchThreadID, uint groupLocalIndex : SV_GroupIndex)
{
    const uint logicalIndex = globalID.x;

    float distance;
    uint physicalIndex;
    const ViewData viewData = ViewDataBuffer;
    const bool visible = isSplatVisible(logicalIndex, viewData, distance, physicalIndex);

    const uint4 ballot = WaveActiveBallot(visible);

    const uint laneIndex = WaveGetLaneIndex();
    const uint prefix = prefixFromBallot(ballot, laneIndex);
    const uint waveCount = countBallot(ballot);

    const uint laneCount = WaveGetLaneCount();
    const uint waveID = groupLocalIndex / laneCount;
    if (laneIndex == 0)
        gWaveCount[waveID] = waveCount;

    GroupMemoryBarrierWithGroupSync();

    if (groupLocalIndex == 0)
    {
        uint running = 0;
        const uint groupWaveCount = GROUP_THREAD_COUNT / laneCount;
        for (uint i = 0; i < groupWaveCount; ++i)
        {
            gWaveOffset[i] = running;
            running += gWaveCount[i];
        }

        uint base = DrawIndirectCommandBuffer[0].instanceCount.add(running);
        gGroupBaseOffset = base;
    }

    GroupMemoryBarrierWithGroupSync();

    const uint finalOffset = gGroupBaseOffset + gWaveOffset[waveID] + prefix;

    if (visible)
    {
        VisibleSplatIndexBuffer[finalOffset] = physicalIndex;
        VisibleSplatDistanceBuffer[finalOffset] = ~0u - asuint(distance);
    }
}
