#include "GlobalDistanceFieldObject.slang"

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
RWStructuredBuffer<uint> GdfState;

[[vk::binding(1, 2)]]
StructuredBuffer<uint> MeshShapeData;

[[vk::binding(2, 2)]]
StructuredBuffer<MeshInstanceData> MeshInstanceDataBuffer;

[[vk::binding(3, 2)]]
Texture3D<float> SourceBrickAtlas;

[[vk::binding(4, 2)]]
SamplerState LinearSampler;

[[vk::binding(5, 2)]]
RWStructuredBuffer<Atomic<uint>> Control;

[[vk::binding(6, 2)]]
StructuredBuffer<uint> CellTiles;

[[vk::binding(7, 2)]]
StructuredBuffer<uint> CullGridHeader;

[[vk::binding(8, 2)]]
StructuredBuffer<uint> CullGridObjects;

[[vk::binding(9, 2)]]
RWStructuredBuffer<uint> FreeList;

[[vk::binding(10, 2)]]
RWStructuredBuffer<Atomic<uint>> FreeListAllocator;

[[vk::binding(11, 2)]]
RWStructuredBuffer<uint> FreeReturnList;

[[vk::binding(12, 2)]]
RWStructuredBuffer<uint> ComposeTiles;

struct GlobalDistanceFieldAllocatePushConstants
{
    uint isDynamicLayer;
    uint freeReturnCapacity;
    int sourceAtlasBrickGridExtent;
};
[[vk::push_constant]]
GlobalDistanceFieldAllocatePushConstants PC;

groupshared uint SharedHasSurface[64];

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 groupId : SV_GroupID, uint3 groupThreadId : SV_GroupThreadID)
{
    uint threadIndex = groupThreadId.x;

    uint cascadeIndex;
    uint3 cellCoordU;
    globalDistanceFieldUnpackTile(CellTiles[groupId.x], cascadeIndex, cellCoordU);
    int3 cellCoord = int3(cellCoordU);

    GlobalDistanceFieldCascadeInfo cascade = globalDistanceFieldCascadeInfoAtIndex(GdfState, cascadeIndex);
    float influence = globalDistanceFieldInfluenceRange(cascade);

    float3 cellCenter;
    float3 cellExtent;
    globalDistanceFieldCellBounds(cascade, cellCoord, cellCenter, cellExtent);
    float cellRadius = length(cellExtent);

    uint3 cullTile = cellCoordU / kGlobalDistanceFieldCullGridFactor;
    uint tileIndex = cascadeIndex * kGlobalDistanceFieldCullTilesPerCascade
        + (cullTile.z * kGlobalDistanceFieldCullGridResolution + cullTile.y) * kGlobalDistanceFieldCullGridResolution + cullTile.x;
    uint objectCount = CullGridHeader[tileIndex * 2u + 0u];
    uint objectOffset = CullGridHeader[tileIndex * 2u + 1u];

    bool hasSurface = false;
    for (uint i = threadIndex; i < objectCount; i += 64u)
    {
        uint meshInstanceIndex = CullGridObjects[objectOffset + i];
        MeshInstanceData meshInstance = MeshInstanceDataBuffer[meshInstanceIndex];
        InstanceData instance = sInstanceData[meshInstance.instanceIndex];
        SparseDistanceFieldObject obj = loadSparseDistanceFieldObject(MeshShapeData, meshInstance.meshShapeDataOffset, PC.sourceAtlasBrickGridExtent);

        GlobalDistanceFieldObjectBounds bounds = globalDistanceFieldObjectBounds(instance, obj, cascade.center);
        if (globalDistanceFieldAabbDistanceSquared(cellCenter, cellExtent, bounds.center, bounds.extent) >= influence * influence)
            continue;

        float3 relativePos = calculateRelativeWorldPosition(cascade.center, instance.objectToWorld.getTranslation()) + cellCenter;
        float3 positionOS = mul(relativePos, instance.worldToObjectRS);
        float dist = globalDistanceFieldDistanceToObject(instance, obj, MeshShapeData, SourceBrickAtlas, LinearSampler, positionOS);
        if (dist + cellRadius >= -influence && dist - cellRadius <= influence)
            hasSurface = true;
    }

    SharedHasSurface[threadIndex] = hasSurface ? 1u : 0u;
    GroupMemoryBarrierWithGroupSync();

    for (uint stride = 32u; stride > 0u; stride >>= 1u)
    {
        if (threadIndex < stride)
            SharedHasSurface[threadIndex] = max(SharedHasSurface[threadIndex], SharedHasSurface[threadIndex + stride]);
        GroupMemoryBarrierWithGroupSync();
    }

    if (threadIndex != 0u)
        return;

    bool isDynamic = PC.isDynamicLayer != 0u;
    uint cellIndex = globalDistanceFieldCellLinearIndex(cascade, cellCoord);
    uint staticTableOffset = globalDistanceFieldLayerIndirectionOffset(cascadeIndex, false);
    uint ownTableOffset = isDynamic ? globalDistanceFieldDynamicOwnLayerIndirectionOffset(cascadeIndex) : staticTableOffset;

    uint slot = GdfState[ownTableOffset + cellIndex];
    bool hasPage = slot != kInvalidSparseBrickIndex;

    if (SharedHasSurface[0] != 0u)
    {
        if (!hasPage)
        {
            uint previousCount = FreeListAllocator[0].add(0xFFFFFFFFu);
            if (previousCount != 0u && previousCount < 0x80000000u)
            {
                slot = FreeList[previousCount - 1];
                hasPage = true;
            }
            else
            {
                FreeListAllocator[0].add(1u);
            }
        }
    }
    else if (hasPage)
    {
        uint returnIndex = Control[kGlobalDistanceFieldControlFreeReturnCount].add(1u);
        if (returnIndex < PC.freeReturnCapacity)
            FreeReturnList[returnIndex] = slot;
        hasPage = false;
    }

    uint ownSlot = hasPage ? slot : kInvalidSparseBrickIndex;
    GdfState[ownTableOffset + cellIndex] = ownSlot;

    if (isDynamic)
    {
        uint staticSlot = GdfState[staticTableOffset + cellIndex];
        GdfState[globalDistanceFieldLayerIndirectionOffset(cascadeIndex, true) + cellIndex] = hasPage ? ownSlot : staticSlot;
    }

    if (hasPage)
    {
        uint composeIndex = Control[kGlobalDistanceFieldControlComposeArgs].add(1u);
        ComposeTiles[composeIndex] = CellTiles[groupId.x];
    }
}
