#pragma once
#include "../Common/WorldCoordinate.slang"
#include "../Common/SparseDistanceField.slang"

// 下面这些常量跟 hyp::kGlobalDistanceField*(GlobalDistanceField.h)必须保持一致
static const int kGlobalDistanceFieldCascadeCount = 4;
static const int kGlobalDistanceFieldBricksPerAxis = 36;
static const float kGlobalDistanceFieldInnermostHalfExtent = 25.0;
static const float kGlobalDistanceFieldInfluenceRangeInVoxels = 4.0;
static const uint kGlobalDistanceFieldCellsPerCascade = 36 * 36 * 36;
static const uint kGlobalDistanceFieldLayerCount = 12;
static const uint kGlobalDistanceFieldCascadeStateWordCount = 12;
static const uint kGlobalDistanceFieldCascadeStateOffset = kGlobalDistanceFieldLayerCount * kGlobalDistanceFieldCellsPerCascade;
static const uint kGlobalDistanceFieldCullGridFactor = 4;
static const uint kGlobalDistanceFieldCullGridResolution = 9;
static const uint kGlobalDistanceFieldCullTilesPerCascade = 729;
static const uint kGlobalDistanceFieldMaxUpdateBounds = 128;
static const uint kGlobalDistanceFieldUpdateBoundsWordCount = 8;
static const uint kGlobalDistanceFieldUpdateRequestCountOffset = 48;
static const uint kGlobalDistanceFieldUpdateRequestBoundsOffset = 56;

// 每个更新层一份的计数器与 indirect 参数, 偏移跟 GlobalDistanceFieldCompositePass.cpp 里的 kControl* 必须保持一致
static const uint kGlobalDistanceFieldControlObjectCounts = 0;
static const uint kGlobalDistanceFieldControlCullGridAllocator = 4;
static const uint kGlobalDistanceFieldControlFreeReturnCount = 5;
static const uint kGlobalDistanceFieldControlCullTileArgs = 6;
static const uint kGlobalDistanceFieldControlCellTileArgs = 9;
static const uint kGlobalDistanceFieldControlComposeArgs = 12;
static const uint kGlobalDistanceFieldControlWordCount = 16;

struct GlobalDistanceFieldCascadeInfo
{
    WorldCoord center;
    float halfExtent;
    int3 scrollCells;
};

GlobalDistanceFieldCascadeInfo globalDistanceFieldMakeCascadeInfo(uint cascadeIndex, uint3 tileBits, uint3 offsetBits, uint3 scrollBits)
{
    GlobalDistanceFieldCascadeInfo info;
    info.center.tile = asint(tileBits);
    info.center.offset = asfloat(offsetBits);
    info.scrollCells = asint(scrollBits);
    info.halfExtent = kGlobalDistanceFieldInnermostHalfExtent * float(1u << cascadeIndex);
    return info;
}

GlobalDistanceFieldCascadeInfo globalDistanceFieldCascadeInfoAtIndex(StructuredBuffer<uint> gdfState, uint cascadeIndex)
{
    uint base = kGlobalDistanceFieldCascadeStateOffset + cascadeIndex * kGlobalDistanceFieldCascadeStateWordCount;
    return globalDistanceFieldMakeCascadeInfo(
        cascadeIndex,
        uint3(gdfState[base + 0], gdfState[base + 1], gdfState[base + 2]),
        uint3(gdfState[base + 3], gdfState[base + 4], gdfState[base + 5]),
        uint3(gdfState[base + 6], gdfState[base + 7], gdfState[base + 8]));
}

GlobalDistanceFieldCascadeInfo globalDistanceFieldCascadeInfoAtIndex(RWStructuredBuffer<uint> gdfState, uint cascadeIndex)
{
    uint base = kGlobalDistanceFieldCascadeStateOffset + cascadeIndex * kGlobalDistanceFieldCascadeStateWordCount;
    return globalDistanceFieldMakeCascadeInfo(
        cascadeIndex,
        uint3(gdfState[base + 0], gdfState[base + 1], gdfState[base + 2]),
        uint3(gdfState[base + 3], gdfState[base + 4], gdfState[base + 5]),
        uint3(gdfState[base + 6], gdfState[base + 7], gdfState[base + 8]));
}

float globalDistanceFieldCellSize(GlobalDistanceFieldCascadeInfo cascade)
{
    return (2.0 * cascade.halfExtent) / float(kGlobalDistanceFieldBricksPerAxis);
}

// 半个体素的边长, 不是一整个
float globalDistanceFieldVoxelExtent(GlobalDistanceFieldCascadeInfo cascade)
{
    return cascade.halfExtent / float(kGlobalDistanceFieldBricksPerAxis * kSparseUniqueBrickSize);
}

float globalDistanceFieldInfluenceRange(GlobalDistanceFieldCascadeInfo cascade)
{
    return kGlobalDistanceFieldInfluenceRangeInVoxels * globalDistanceFieldCellSize(cascade) / float(kSparseUniqueBrickSize);
}

uint globalDistanceFieldLayerIndirectionOffset(uint cascadeIndex, bool isDynamicLayer)
{
    uint layerGlobalIndex = cascadeIndex * 2u + (isDynamicLayer ? 1u : 0u);
    return layerGlobalIndex * kGlobalDistanceFieldCellsPerCascade;
}

uint globalDistanceFieldDynamicOwnLayerIndirectionOffset(uint cascadeIndex)
{
    return (uint(kGlobalDistanceFieldCascadeCount) * 2u + cascadeIndex) * kGlobalDistanceFieldCellsPerCascade;
}

// 环形寻址: 页表槽位只取决于绝对格子编号 mod 36, 相机移动时已有格子的槽位不变
uint globalDistanceFieldCellLinearIndex(GlobalDistanceFieldCascadeInfo cascade, int3 cellCoord)
{
    uint3 slot = uint3(cellCoord + cascade.scrollCells) % uint3(36u, 36u, 36u);
    return (slot.z * 36u + slot.y) * 36u + slot.x;
}

void globalDistanceFieldCellBounds(GlobalDistanceFieldCascadeInfo cascade, int3 cellCoord, out float3 center, out float3 extent)
{
    float cellSize = globalDistanceFieldCellSize(cascade);
    center = (float3(cellCoord) + 0.5 - 0.5 * float(kGlobalDistanceFieldBricksPerAxis)) * cellSize;
    extent = float3(0.5 * cellSize);
}

float globalDistanceFieldAabbDistanceSquared(float3 centerA, float3 extentA, float3 centerB, float3 extentB)
{
    float3 axisDistances = max(abs(centerB - centerA) - (extentA + extentB), float3(0.0));
    return dot(axisDistances, axisDistances);
}

uint globalDistanceFieldPackTile(uint cascadeIndex, uint3 coord)
{
    return coord.x | (coord.y << 6u) | (coord.z << 12u) | (cascadeIndex << 18u);
}

void globalDistanceFieldUnpackTile(uint packedTile, out uint cascadeIndex, out uint3 coord)
{
    coord = uint3(packedTile & 63u, (packedTile >> 6u) & 63u, (packedTile >> 12u) & 63u);
    cascadeIndex = (packedTile >> 18u) & 3u;
}
