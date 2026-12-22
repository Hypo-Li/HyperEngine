// 顶点数据是 triangle soup(见 ClusterBuilder.cpp): 所有 cluster 拼成一份连续 buffer, 每 3 个
// 连续顶点是一个三角形。不用传统顶点缓冲, 靠 SV_VertexID 从 storage buffer 里拉取 position
// (vertex pulling), 因此没有 VertexLayout。SV_VertexID 现在是"压缩后"的下标, 不直接对应
// ClusterPositionsBuffer——真正的原始顶点下标要先查 ClusterCull.slang 剔除产出的
// CompactedVertexSourceIndex。
//
// 片元只写 VBuffer: ((clusterId + 1) << 8) | 簇内三角形序号, 0 表示没有几何。位布局同 UE
// NaniteDataDecode.ush::PackVisPixelX。

struct ViewData
{
    float4x4 worldToView;
    float4x4 viewToClip;
    // 跟 GroupTraversal.slang/ClusterCull.slang 共用同一份 C++ 端布局(ClusterVisualizeViewData,
    // 272 字节)。中间两个 prev 矩阵这个 pass 用不到, 但必须占位——缺了它们 viewport 会落在
    // offset 128 读到 prevWorldToView, 属于同类布局错位的隐患。
    float4x4 prevWorldToView;
    float4x4 prevViewToClip;
    float4 viewport;
};
[[vk::binding(0, 0)]]
ConstantBuffer<ViewData> ViewDataBuffer;

// 每个 cluster 一段位置流, 起点是 ClusterPositionOffsets[clusterId](单位: 字): 开头 4 个字是
// 三个轴的格数最小值(int)和三个轴的位宽(各 5 位), 后面按"顶点 x 轴, y 轴, z 轴"连续排列相对最小值的格数。
[[vk::binding(1, 0)]]
StructuredBuffer<uint> ClusterPositionsBuffer;

[[vk::binding(5, 0)]]
StructuredBuffer<uint> ClusterPositionOffsets;

[[vk::binding(2, 0)]]
StructuredBuffer<uint> TriangleClusterIds;

[[vk::binding(3, 0)]]
StructuredBuffer<uint> CompactedVertexSourceIndex;

struct ClusterData
{
    float4 sphereBounds;
    float4 coneAxisCutoff;
    float4 parentLODBounds; // 选 LOD 用, 见 GroupTraversal.slang, 这里不用
    uint vertexOffset;
    uint triangleCount;
    uint level;
    float parentLODError;
};
[[vk::binding(4, 0)]]
StructuredBuffer<ClusterData> ClusterDataBuffer;

struct Varyings
{
    float4 svPosition : SV_Position;
};

struct VSStageOutput
{
    Varyings varyings;
    nointerpolation uint visValue : TEXCOORD0;
};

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

[shader("vertex")]
VSStageOutput VertexMain(uint compactedVertexId : SV_VertexID)
{
    Varyings output;
    const uint sourceVertexId = CompactedVertexSourceIndex[compactedVertexId];
    const uint triangleIndex = sourceVertexId / 3;
    const uint clusterId = TriangleClusterIds[triangleIndex];
    const uint clusterVertexOffset = ClusterDataBuffer[clusterId].vertexOffset;

    const float3 position = decodeClusterPosition(clusterId, sourceVertexId - clusterVertexOffset);
    const float4 viewSpace = mul(float4(position, 1.0), ViewDataBuffer.worldToView);
    output.svPosition = mul(viewSpace, ViewDataBuffer.viewToClip);

    const uint triangleInCluster = triangleIndex - clusterVertexOffset / 3;
    VSStageOutput stageOutput;
    stageOutput.varyings = output;
    stageOutput.visValue = ((clusterId + 1u) << 8u) | triangleInCluster;
    return stageOutput;
}

[shader("fragment")]
uint FragmentMain(nointerpolation uint visValue : TEXCOORD0) : SV_Target
{
    return visValue;
}
