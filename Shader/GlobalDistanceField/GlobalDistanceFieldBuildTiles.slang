#include "../Common/Binding.slang"
#include "GlobalDistanceFieldState.slang"

[[vk::binding(0, 2)]]
StructuredBuffer<uint> GdfState;

[[vk::binding(1, 2)]]
RWStructuredBuffer<Atomic<uint>> Control;

[[vk::binding(2, 2)]]
RWStructuredBuffer<uint> CellTiles;

[[vk::binding(3, 2)]]
RWStructuredBuffer<uint> CullTiles;

[[vk::binding(1, 3)]]
StructuredBuffer<uint> sIndices;

struct GlobalDistanceFieldBuildTilesPushConstants
{
    uint layer;
};
[[vk::push_constant]]
GlobalDistanceFieldBuildTilesPushConstants PC;

groupshared uint SharedBoundsList[kGlobalDistanceFieldMaxUpdateBounds];
groupshared Atomic<uint> SharedBoundsCount;
groupshared Atomic<uint> SharedCellMask[2];

void loadUpdateBounds(uint cascadeIndex, uint boundsIndex, out float3 center, out float3 extent, out float influenceScale)
{
    uint base = kGlobalDistanceFieldUpdateRequestBoundsOffset
        + ((PC.layer * uint(kGlobalDistanceFieldCascadeCount) + cascadeIndex) * kGlobalDistanceFieldMaxUpdateBounds + boundsIndex) * kGlobalDistanceFieldUpdateBoundsWordCount;
    center = asfloat(uint3(sIndices[base + 0], sIndices[base + 1], sIndices[base + 2]));
    influenceScale = asfloat(sIndices[base + 3]) > 0.0 ? 1.0 : 0.0;
    extent = asfloat(uint3(sIndices[base + 4], sIndices[base + 5], sIndices[base + 6]));
}

[shader("compute")]
[numthreads(4, 4, 4)]
void ComputeMain(uint3 groupId : SV_GroupID, uint3 groupThreadId : SV_GroupThreadID)
{
    uint threadIndex = (groupThreadId.z * 4u + groupThreadId.y) * 4u + groupThreadId.x;
    uint cascadeIndex = groupId.z / kGlobalDistanceFieldCullGridResolution;
    uint3 cullTile = uint3(groupId.x, groupId.y, groupId.z % kGlobalDistanceFieldCullGridResolution);

    if (threadIndex == 0u)
    {
        SharedBoundsCount.store(0u);
        SharedCellMask[0].store(0u);
        SharedCellMask[1].store(0u);
    }
    GroupMemoryBarrierWithGroupSync();

    GlobalDistanceFieldCascadeInfo cascade = globalDistanceFieldCascadeInfoAtIndex(GdfState, cascadeIndex);
    float cellSize = globalDistanceFieldCellSize(cascade);
    float influence = globalDistanceFieldInfluenceRange(cascade);
    float influenceSquared = influence * influence;
    uint boundsCount = sIndices[kGlobalDistanceFieldUpdateRequestCountOffset + PC.layer * uint(kGlobalDistanceFieldCascadeCount) + cascadeIndex];

    float3 tileCenter = (float3(cullTile) * float(kGlobalDistanceFieldCullGridFactor) + 0.5 * float(kGlobalDistanceFieldCullGridFactor) - 0.5 * float(kGlobalDistanceFieldBricksPerAxis)) * cellSize;
    float3 tileExtent = float3(0.5 * float(kGlobalDistanceFieldCullGridFactor) * cellSize);

    for (uint boundsIndex = threadIndex; boundsIndex < boundsCount; boundsIndex += 64u)
    {
        float3 boundsCenter;
        float3 boundsExtent;
        float influenceScale;
        loadUpdateBounds(cascadeIndex, boundsIndex, boundsCenter, boundsExtent, influenceScale);

        if (globalDistanceFieldAabbDistanceSquared(boundsCenter, boundsExtent, tileCenter, tileExtent) <= influenceSquared * influenceScale)
        {
            uint destIndex = SharedBoundsCount.add(1u);
            if (destIndex < kGlobalDistanceFieldMaxUpdateBounds)
                SharedBoundsList[destIndex] = boundsIndex;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    int3 cellCoord = int3(cullTile * kGlobalDistanceFieldCullGridFactor + groupThreadId);
    float3 cellCenter;
    float3 cellExtent;
    globalDistanceFieldCellBounds(cascade, cellCoord, cellCenter, cellExtent);

    bool needsUpdate = false;
    uint culledCount = min(SharedBoundsCount.load(), kGlobalDistanceFieldMaxUpdateBounds);
    for (uint listIndex = 0; listIndex < culledCount && !needsUpdate; ++listIndex)
    {
        float3 boundsCenter;
        float3 boundsExtent;
        float influenceScale;
        loadUpdateBounds(cascadeIndex, SharedBoundsList[listIndex], boundsCenter, boundsExtent, influenceScale);

        needsUpdate = globalDistanceFieldAabbDistanceSquared(boundsCenter, boundsExtent, cellCenter, cellExtent) <= influenceSquared * influenceScale;
    }

    if (needsUpdate)
        SharedCellMask[threadIndex / 32u].add(1u << (threadIndex % 32u));
    GroupMemoryBarrierWithGroupSync();

    if (threadIndex == 0u && (SharedCellMask[0].load() | SharedCellMask[1].load()) != 0u)
    {
        uint destIndex = Control[kGlobalDistanceFieldControlCullTileArgs].add(1u);
        CullTiles[destIndex] = globalDistanceFieldPackTile(cascadeIndex, cullTile);
    }

    if (needsUpdate)
    {
        uint destIndex = Control[kGlobalDistanceFieldControlCellTileArgs].add(1u);
        CellTiles[destIndex] = globalDistanceFieldPackTile(cascadeIndex, uint3(cellCoord));
    }
}
