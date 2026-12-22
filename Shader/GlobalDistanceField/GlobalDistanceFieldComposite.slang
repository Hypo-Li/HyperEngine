// 动态层把同一格静态层 brick 的结果当起点取 min, 查询端只读动态层这一份
#include "GlobalDistanceFieldObject.slang"

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<uint> GdfState;

[[vk::binding(1, 2)]]
StructuredBuffer<uint> MeshShapeData;

[[vk::binding(2, 2)]]
Texture3D<float> SourceBrickAtlas;

[[vk::binding(3, 2)]]
SamplerState LinearSampler;

[[vk::binding(4, 2)]]
[format("r8")]
RWTexture3D<float> OutputBrickAtlas;

[[vk::binding(5, 2)]]
StructuredBuffer<MeshInstanceData> MeshInstanceDataBuffer;

[[vk::binding(6, 2)]]
RWStructuredBuffer<uint> ObjectGrid;

[[vk::binding(7, 2)]]
StructuredBuffer<uint> ComposeTiles;

[[vk::binding(8, 2)]]
StructuredBuffer<uint> CullGridHeader;

[[vk::binding(9, 2)]]
StructuredBuffer<uint> CullGridObjects;

struct GlobalDistanceFieldCompositePushConstants
{
    int sourceAtlasBrickGridExtent;
    int outputAtlasBrickGridExtent;
    uint isDynamicLayer;
};
[[vk::push_constant]]
GlobalDistanceFieldCompositePushConstants PC;

static const uint kMaxCulledObjects = 511;
groupshared Atomic<uint> SharedCulledObjectCount;
groupshared uint SharedCulledObjects[kMaxCulledObjects];

[shader("compute")]
[numthreads(8, 8, 8)]
void ComputeMain(uint3 groupId : SV_GroupID, uint3 localId : SV_GroupThreadID, uint groupIndex : SV_GroupIndex)
{
    uint cascadeIndex;
    uint3 cellCoordU;
    globalDistanceFieldUnpackTile(ComposeTiles[groupId.x], cascadeIndex, cellCoordU);
    int3 cellCoord = int3(cellCoordU);

    GlobalDistanceFieldCascadeInfo cascade = globalDistanceFieldCascadeInfoAtIndex(GdfState, cascadeIndex);
    float cellSize = globalDistanceFieldCellSize(cascade);
    float voxelWorldSize = cellSize / float(kSparseUniqueBrickSize);
    float influenceRange = globalDistanceFieldInfluenceRange(cascade);
    float influenceSquared = influenceRange * influenceRange;

    bool isDynamic = PC.isDynamicLayer != 0u;
    uint cellIndex = globalDistanceFieldCellLinearIndex(cascade, cellCoord);
    uint staticTableOffset = globalDistanceFieldLayerIndirectionOffset(cascadeIndex, false);
    uint ownTableOffset = isDynamic ? globalDistanceFieldDynamicOwnLayerIndirectionOffset(cascadeIndex) : staticTableOffset;
    uint brickIndex = GdfState[ownTableOffset + cellIndex];

    float3 cellCenter;
    float3 cellExtent;
    globalDistanceFieldCellBounds(cascade, cellCoord, cellCenter, cellExtent);
    float3 cellMin = cellCenter - cellExtent;
    float3 voxelPosRel = cellMin + float3(localId) * voxelWorldSize;

    // 偶数 localId 的体素中心就是 Object Grid 格子的采样中心
    bool writesObjectGridCell = all((localId % 2u) == 0u);
    uint3 objectGridCellCoord = localId / 2u;
    uint objectGridCellLinearIndex = globalDistanceFieldObjectGridCellLinearIndex(objectGridCellCoord);
    GlobalDistanceFieldObjectGridCell objectGridCell = initGlobalDistanceFieldObjectGridCell();
    float voxelExtent = 0.5 * voxelWorldSize;
    float objectGridCellExtent = globalDistanceFieldObjectGridCellHalfExtent(voxelExtent);
    float3 objectGridCellCenter = cellMin
        + (float3(objectGridCellCoord) + 0.5) * (cellSize / float(kGlobalDistanceFieldObjectGridCellsPerBrickAxis));
    float cardInterpolationRange = kGlobalDistanceFieldObjectGridCardInterpolationRangeInVoxels * voxelExtent;

    float minDist = influenceRange;

    if (isDynamic)
    {
        uint staticSlot = GdfState[staticTableOffset + cellIndex];
        if (staticSlot != kInvalidSparseBrickIndex)
        {
            int3 staticAtlasOrigin = sparseBrickSlotToAtlasOrigin(staticSlot, PC.outputAtlasBrickGridExtent);
            minDist = decodeSignedDistance(OutputBrickAtlas[staticAtlasOrigin + int3(localId)], influenceRange);

            if (writesObjectGridCell)
            {
                uint staticEntryOffset = globalDistanceFieldObjectGridEntryOffset(staticSlot, objectGridCellLinearIndex);
                for (uint k = 0; k < kGlobalDistanceFieldObjectGridCellCapacity; ++k)
                    objectGridCell.entries[k] = ObjectGrid[staticEntryOffset + k];
            }
        }
    }

    uint cullTileIndex = cascadeIndex * kGlobalDistanceFieldCullTilesPerCascade
        + ((cellCoordU.z / kGlobalDistanceFieldCullGridFactor) * kGlobalDistanceFieldCullGridResolution
            + (cellCoordU.y / kGlobalDistanceFieldCullGridFactor)) * kGlobalDistanceFieldCullGridResolution
        + (cellCoordU.x / kGlobalDistanceFieldCullGridFactor);
    uint cullObjectCount = CullGridHeader[cullTileIndex * 2u + 0u];
    uint cullObjectOffset = CullGridHeader[cullTileIndex * 2u + 1u];

    for (uint passStart = 0; passStart < cullObjectCount; passStart += kMaxCulledObjects)
    {
        uint passEnd = min(passStart + kMaxCulledObjects, cullObjectCount);

        if (groupIndex == 0u)
            SharedCulledObjectCount.store(0u);
        GroupMemoryBarrierWithGroupSync();

        for (uint i = passStart + groupIndex; i < passEnd; i += 512u)
        {
            uint meshInstanceIndex = CullGridObjects[cullObjectOffset + i];
            MeshInstanceData meshInstance = MeshInstanceDataBuffer[meshInstanceIndex];
            InstanceData instance = sInstanceData[meshInstance.instanceIndex];
            SparseDistanceFieldObject obj = loadSparseDistanceFieldObject(MeshShapeData, meshInstance.meshShapeDataOffset, PC.sourceAtlasBrickGridExtent);
            GlobalDistanceFieldObjectBounds bounds = globalDistanceFieldObjectBounds(instance, obj, cascade.center);

            if (globalDistanceFieldAabbDistanceSquared(cellCenter, cellExtent, bounds.center, bounds.extent) < influenceSquared)
            {
                uint destIndex = SharedCulledObjectCount.add(1u);
                SharedCulledObjects[destIndex] = meshInstanceIndex;
            }
        }
        GroupMemoryBarrierWithGroupSync();

        uint culledCount = SharedCulledObjectCount.load();
        for (uint listIndex = 0; listIndex < culledCount; ++listIndex)
        {
            uint meshInstanceIndex = SharedCulledObjects[listIndex];
            MeshInstanceData meshInstance = MeshInstanceDataBuffer[meshInstanceIndex];
            InstanceData instance = sInstanceData[meshInstance.instanceIndex];
            SparseDistanceFieldObject obj = loadSparseDistanceFieldObject(MeshShapeData, meshInstance.meshShapeDataOffset, PC.sourceAtlasBrickGridExtent);

            float3 relativePos = calculateRelativeWorldPosition(cascade.center, instance.objectToWorld.getTranslation()) + voxelPosRel;
            float3 positionOS = mul(relativePos, instance.worldToObjectRS);
            float dist = globalDistanceFieldDistanceToObject(instance, obj, MeshShapeData, SourceBrickAtlas, LinearSampler, positionOS);
            minDist = min(minDist, dist);

            if (writesObjectGridCell)
            {
                GlobalDistanceFieldObjectBounds bounds = globalDistanceFieldObjectBounds(instance, obj, cascade.center);
                float3 separation = max(abs(objectGridCellCenter - bounds.center) - (bounds.extent + float3(objectGridCellExtent)), float3(0.0));
                if (dot(separation, separation) <= cardInterpolationRange * cardInterpolationRange)
                    addToGlobalDistanceFieldObjectGridCell(objectGridCell, meshInstanceIndex, dist, voxelExtent);
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }

    int3 outputAtlasOrigin = sparseBrickSlotToAtlasOrigin(brickIndex, PC.outputAtlasBrickGridExtent);
    OutputBrickAtlas.Store(outputAtlasOrigin + int3(localId), encodeSignedDistance(minDist, influenceRange));

    if (writesObjectGridCell)
    {
        sortGlobalDistanceFieldObjectGridCell(objectGridCell);
        uint entryOffset = globalDistanceFieldObjectGridEntryOffset(brickIndex, objectGridCellLinearIndex);
        for (uint k = 0; k < kGlobalDistanceFieldObjectGridCellCapacity; ++k)
            ObjectGrid[entryOffset + k] = objectGridCell.entries[k];
    }
}
