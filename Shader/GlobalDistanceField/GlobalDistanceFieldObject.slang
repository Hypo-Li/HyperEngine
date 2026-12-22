#pragma once
#include "../Common/Binding.slang"
#include "GlobalDistanceFieldState.slang"
#include "GlobalDistanceFieldObjectGrid.slang"

struct GlobalDistanceFieldObjectBounds
{
    float3 center;
    float3 extent;
};

GlobalDistanceFieldObjectBounds globalDistanceFieldObjectBounds(InstanceData instance, SparseDistanceFieldObject obj, WorldCoord origin)
{
    float3 localCenter = 0.5 * (obj.boundsMin + obj.boundsMax);
    float3 localHalf = 0.5 * (obj.boundsMax - obj.boundsMin);
    float3x3 rs = instance.objectToWorldRS;

    GlobalDistanceFieldObjectBounds bounds;
    bounds.center = calculateRelativeWorldPosition(instance.objectToWorld.getTranslation(), origin) + mul(localCenter, rs);
    bounds.extent = abs(rs[0]) * localHalf.x + abs(rs[1]) * localHalf.y + abs(rs[2]) * localHalf.z;
    return bounds;
}

// 包围盒外逐轴乘各自的世界缩放, 包围盒内的窄带值只能保守地乘最小缩放
float globalDistanceFieldDistanceToObject(
    InstanceData instance,
    SparseDistanceFieldObject obj,
    StructuredBuffer<uint> meshShapeData,
    Texture3D<float> sourceBrickAtlas,
    SamplerState linearSampler,
    float3 positionOS)
{
    float3x3 rs = instance.objectToWorldRS;
    float3 worldScale = float3(length(rs[0]), length(rs[1]), length(rs[2]));
    float volumeScale = min(worldScale.x, min(worldScale.y, worldScale.z));

    float3 boundsCenterOS = 0.5 * (obj.boundsMin + obj.boundsMax);
    float3 innerHalfExtentOS = sparseDistanceFieldHalfExtentWithoutBorder(obj);
    float3 clampedPositionOS = clamp(positionOS, boundsCenterOS - innerHalfExtentOS, boundsCenterOS + innerHalfExtentOS);
    float3 outsideDeltaOS = abs(positionOS - boundsCenterOS) - innerHalfExtentOS;
    float3 toBox = outsideDeltaOS * worldScale;
    float distanceToBoxOutside = length(max(toBox, float3(0.0)));
    float distanceToBoxInside = min(0.0, max(toBox.x, max(toBox.y, toBox.z)));
    float distanceToBox = distanceToBoxOutside + distanceToBoxInside;

    float innerDist = sampleSparseDistanceFieldClamped(obj, meshShapeData, sourceBrickAtlas, linearSampler, clampedPositionOS) * volumeScale;
    return max(innerDist + max(0.0, distanceToBox), distanceToBox);
}
