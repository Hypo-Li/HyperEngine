#include "GlobalDistanceFieldObject.slang"

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<uint> GdfState;

[[vk::binding(1, 2)]]
StructuredBuffer<uint> MeshShapeData;

[[vk::binding(2, 2)]]
StructuredBuffer<MeshInstanceData> MeshInstanceDataBuffer;

[[vk::binding(3, 2)]]
RWStructuredBuffer<Atomic<uint>> Control;

[[vk::binding(4, 2)]]
StructuredBuffer<uint> ObjectList;

[[vk::binding(5, 2)]]
StructuredBuffer<uint> CullTiles;

[[vk::binding(6, 2)]]
RWStructuredBuffer<uint> CullGridHeader;

[[vk::binding(7, 2)]]
RWStructuredBuffer<uint> CullGridObjects;

struct GlobalDistanceFieldCullGridPushConstants
{
    uint instanceCapacity;
    uint objectArrayCapacity;
};
[[vk::push_constant]]
GlobalDistanceFieldCullGridPushConstants PC;

groupshared Atomic<uint> SharedObjectCount;
groupshared uint SharedStartOffset;
groupshared uint SharedWriteLimit;

bool objectIntersectsTile(uint meshInstanceIndex, GlobalDistanceFieldCascadeInfo cascade, float3 tileCenter, float3 tileExtent, float influenceSquared)
{
    MeshInstanceData meshInstance = MeshInstanceDataBuffer[meshInstanceIndex];
    InstanceData instance = sInstanceData[meshInstance.instanceIndex];
    SparseDistanceFieldObject obj = loadSparseDistanceFieldObject(MeshShapeData, meshInstance.meshShapeDataOffset, 0);
    GlobalDistanceFieldObjectBounds bounds = globalDistanceFieldObjectBounds(instance, obj, cascade.center);
    return globalDistanceFieldAabbDistanceSquared(tileCenter, tileExtent, bounds.center, bounds.extent) <= influenceSquared;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 groupId : SV_GroupID, uint3 groupThreadId : SV_GroupThreadID)
{
    uint threadIndex = groupThreadId.x;

    uint cascadeIndex;
    uint3 tile;
    globalDistanceFieldUnpackTile(CullTiles[groupId.x], cascadeIndex, tile);

    GlobalDistanceFieldCascadeInfo cascade = globalDistanceFieldCascadeInfoAtIndex(GdfState, cascadeIndex);
    float cellSize = globalDistanceFieldCellSize(cascade);
    float influence = globalDistanceFieldInfluenceRange(cascade);
    float influenceSquared = influence * influence;

    float3 tileCenter = (float3(tile) * float(kGlobalDistanceFieldCullGridFactor) + 0.5 * float(kGlobalDistanceFieldCullGridFactor) - 0.5 * float(kGlobalDistanceFieldBricksPerAxis)) * cellSize;
    float3 tileExtent = float3(0.5 * float(kGlobalDistanceFieldCullGridFactor) * cellSize);

    uint objectCount = Control[kGlobalDistanceFieldControlObjectCounts + cascadeIndex].load();
    uint tileIndex = cascadeIndex * kGlobalDistanceFieldCullTilesPerCascade
        + (tile.z * kGlobalDistanceFieldCullGridResolution + tile.y) * kGlobalDistanceFieldCullGridResolution + tile.x;

    if (threadIndex == 0u)
        SharedObjectCount.store(0u);
    GroupMemoryBarrierWithGroupSync();

    for (uint i = threadIndex; i < objectCount; i += 64u)
    {
        uint meshInstanceIndex = ObjectList[cascadeIndex * PC.instanceCapacity + i];
        if (objectIntersectsTile(meshInstanceIndex, cascade, tileCenter, tileExtent, influenceSquared))
            SharedObjectCount.add(1u);
    }
    GroupMemoryBarrierWithGroupSync();

    if (threadIndex == 0u)
    {
        uint count = SharedObjectCount.load();
        uint startOffset = Control[kGlobalDistanceFieldControlCullGridAllocator].add(count);

        uint available = startOffset < PC.objectArrayCapacity ? PC.objectArrayCapacity - startOffset : 0u;
        uint writtenCount = min(count, available);

        CullGridHeader[tileIndex * 2u + 0u] = writtenCount;
        CullGridHeader[tileIndex * 2u + 1u] = startOffset;
        SharedStartOffset = startOffset;
        SharedWriteLimit = writtenCount;
        SharedObjectCount.store(0u);
    }
    GroupMemoryBarrierWithGroupSync();

    for (uint i = threadIndex; i < objectCount; i += 64u)
    {
        uint meshInstanceIndex = ObjectList[cascadeIndex * PC.instanceCapacity + i];
        if (objectIntersectsTile(meshInstanceIndex, cascade, tileCenter, tileExtent, influenceSquared))
        {
            uint destIndex = SharedObjectCount.add(1u);
            if (destIndex < SharedWriteLimit)
                CullGridObjects[SharedStartOffset + destIndex] = meshInstanceIndex;
        }
    }
}
