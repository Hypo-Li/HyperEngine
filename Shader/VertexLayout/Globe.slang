#pragma once

#define DRAW_BINDING_COUNT 9

#ifndef VERTEX_PROCEDURAL
#define VERTEX_PROCEDURAL 1
#endif

#define VERTEX_VIEW_SPACE_POSITION 1

#include <VertexLayout/VertexInput.slang>

struct GlobeTileRecord
{
    int4 centerTile;
    float4 centerOffset;
    float4 trig;
    float4 span;
    uint4 info;
    float4 imageryTransform;
    float4 elevationTransform;
    uint2 layers;
    float elevationExaggeration;
    float padding;
    uint4 neighborIndex;
    int4 neighborLevelDelta;
    float4 overlayTransform[3];
    uint4 overlayLayers;
    float4 imageryOpacity;
};

[[vk::binding(2, 3)]]
StructuredBuffer<GlobeTileRecord> sGlobeTiles;

[[vk::binding(3, 3)]]
Texture2DArray<float4> sGlobeImagery;

[[vk::binding(4, 3)]]
Texture2DArray<float4> sGlobeOverlay0;

[[vk::binding(5, 3)]]
Texture2DArray<float4> sGlobeOverlay1;

[[vk::binding(6, 3)]]
Texture2DArray<float4> sGlobeOverlay2;

[[vk::binding(7, 3)]]
SamplerState sGlobeImagerySampler;

[[vk::binding(8, 3)]]
Texture2DArray<float> sGlobeElevation;

// kGlobeTilesPerView 与 kGlobeGridSegments 必须跟 GlobeManager 里的对应常量一致
static const uint kGlobeTilesPerView = 256;
static const uint kGlobeGridSegments = 63;
static const float kGlobeEccentricitySq = 0.00669437999014133;
static const float kGlobeSemiMajorAxis = 6378137.0;

// neighborIndex 里表示没有邻居的值; 方向顺序是 北、南、西、东
static const uint kGlobeNoNeighbor = 0xffffffffu;

static const uint kGlobeGridStride = kGlobeGridSegments + 1;
static const uint kGlobeGridVertexCount = kGlobeGridStride * kGlobeGridStride;

uint getGlobeTileIndex(in VSInput vsi)
{
    return sIndices[vsi.instanceID * 2u] * kGlobeTilesPerView + sIndices[vsi.instanceID * 2u + 1u];
}

// side: 0 北, 1 南, 2 西, 3 东
void decodeGlobeGridVertex(uint vertexId, out uint gridI, out uint gridJ, out float skirtScale)
{
    if (vertexId < kGlobeGridVertexCount)
    {
        gridJ = vertexId / kGlobeGridStride;
        gridI = vertexId % kGlobeGridStride;
        skirtScale = 0.0;
    }
    else
    {
        const uint skirtId = vertexId - kGlobeGridVertexCount;
        const uint side = skirtId / kGlobeGridStride;
        const uint k = skirtId % kGlobeGridStride;
        gridI = (side == 2u) ? 0u : ((side == 3u) ? kGlobeGridSegments : k);
        gridJ = (side == 0u) ? 0u : ((side == 1u) ? kGlobeGridSegments : k);
        skirtScale = 1.0;
    }
}

// |x| <= pi/2
float globeSinSmall(float x)
{
    const float x2 = x * x;
    return x * (1.0 + x2 * (-1.0 / 6.0 + x2 * (1.0 / 120.0 + x2 * (-1.0 / 5040.0 + x2 * (1.0 / 362880.0 + x2 * (-1.0 / 39916800.0))))));
}

float globeCosSmall(float x)
{
    const float x2 = x * x;
    return 1.0 + x2 * (-0.5 + x2 * (1.0 / 24.0 + x2 * (-1.0 / 720.0 + x2 * (1.0 / 40320.0 + x2 * (-1.0 / 3628800.0 + x2 * (1.0 / 479001600.0))))));
}

struct GlobeVertex
{
    float3 offset;
    float3 normal;
    float3 east;
    float3 north;
};

// u 向东、v 向南, 返回高度 0 处相对瓦片中心的 ECEF 偏移
GlobeVertex evaluateGlobeVertex(GlobeTileRecord rec, float u, float v)
{
    const float sinLon0 = rec.trig.x;
    const float cosLon0 = rec.trig.y;
    const float sinLat0 = rec.trig.z;
    const float cosLat0 = rec.trig.w;
    const float primeVertical = rec.span.z;

    const float dLon = (2.0 * u - 1.0) * rec.span.x;
    const float dLat = (1.0 - 2.0 * v) * rec.span.y;

    const float sinDLon = globeSinSmall(dLon);
    const float cosDLon = globeCosSmall(dLon);
    const float sinHalfDLon = globeSinSmall(0.5 * dLon);
    const float cosHalfDLon = globeCosSmall(0.5 * dLon);
    const float sinLon = sinLon0 * cosDLon + cosLon0 * sinDLon;
    const float cosLon = cosLon0 * cosDLon - sinLon0 * sinDLon;
    const float sinMidLon = sinLon0 * cosHalfDLon + cosLon0 * sinHalfDLon;
    const float cosMidLon = cosLon0 * cosHalfDLon - sinLon0 * sinHalfDLon;

    const float sinDLat = globeSinSmall(dLat);
    const float cosDLat = globeCosSmall(dLat);
    const float sinHalfDLat = globeSinSmall(0.5 * dLat);
    const float cosHalfDLat = globeCosSmall(0.5 * dLat);
    const float sinLat = sinLat0 * cosDLat + cosLat0 * sinDLat;
    const float cosLat = cosLat0 * cosDLat - sinLat0 * sinDLat;
    const float sinMidLat = sinLat0 * cosHalfDLat + cosLat0 * sinHalfDLat;
    const float cosMidLat = cosLat0 * cosHalfDLat - sinLat0 * sinHalfDLat;

    const float sqrtU0 = sqrt(1.0 - kGlobeEccentricitySq * sinLat0 * sinLat0);
    const float sqrtU = sqrt(1.0 - kGlobeEccentricitySq * sinLat * sinLat);
    const float uDiff = kGlobeEccentricitySq * sinDLat * (sinLat0 * cosLat + cosLat0 * sinLat);
    const float dN = kGlobeSemiMajorAxis * uDiff / (sqrtU * sqrtU0 * (sqrtU0 + sqrtU));

    const float dCosLat = -2.0 * sinMidLat * sinHalfDLat;
    const float dSinLat = 2.0 * cosMidLat * sinHalfDLat;
    const float dCosLon = -2.0 * sinMidLon * sinHalfDLon;
    const float dSinLon = 2.0 * cosMidLon * sinHalfDLon;

    const float rho0 = primeVertical * cosLat0;
    const float dRho = dN * cosLat + primeVertical * dCosLat;
    const float dZ = (1.0 - kGlobeEccentricitySq) * (dN * sinLat + primeVertical * dSinLat);

    GlobeVertex result;
    result.offset = float3(dRho * cosLon + rho0 * dCosLon, dRho * sinLon + rho0 * dSinLon, dZ);
    result.normal = float3(cosLat * cosLon, cosLat * sinLon, sinLat);
    result.east = float3(-sinLon, cosLon, 0.0);
    result.north = float3(-sinLat * cosLon, -sinLat * sinLon, cosLat);
    return result;
}

uint getInstanceIndex(in VSInput vsi)
{
    return sGlobeTiles[getGlobeTileIndex(vsi)].info.w;
}

uint getSubInstanceIndex(in VSInput vsi)
{
    return getGlobeTileIndex(vsi);
}

float2 getGlobeTileUv(in VSInput vsi)
{
    uint gridI;
    uint gridJ;
    float skirtScale;
    decodeGlobeGridVertex(vsi.vertexID, gridI, gridJ, skirtScale);
    return float2(gridI, gridJ) / float(kGlobeGridSegments);
}

// 必须跟 GlobeTile.h 里的 kGlobeElevationTileSize 一致
static const float kGlobeElevationTexels = 64.0;

// 逻辑 UV 距整数纹素在这个范围内就按落在纹素上处理
static const float kGlobeTexelSnapTolerance = 1.0e-3;

// 原始高程, 不含夸张系数。高程纹理的第 j 个纹素在瓦片范围的 j / (kGlobeElevationTexels - 1) 处,
// 所以逻辑 UV 要先映射成纹理 UV; 瓦片用自己的内容且恰好落在纹素上时直接 Load
float sampleGlobeElevation(GlobeTileRecord rec, float2 tileUv)
{
    const float2 texel = tileUv * (kGlobeElevationTexels - 1.0);
    const float2 nearestTexel = round(texel);
    if (all(rec.elevationTransform == float4(1.0, 1.0, 0.0, 0.0)) && all(abs(texel - nearestTexel) < kGlobeTexelSnapTolerance))
    {
        const int2 coord = clamp(int2(nearestTexel), int2(0, 0), int2(int(kGlobeElevationTexels) - 1, int(kGlobeElevationTexels) - 1));
        return sGlobeElevation.Load(int4(coord, int(rec.layers.y), 0));
    }

    const float2 uv = rec.elevationTransform.xy * tileUv + rec.elevationTransform.zw;
    const float2 textureUv = (uv * (kGlobeElevationTexels - 1.0) + 0.5) / kGlobeElevationTexels;
    return sGlobeElevation.SampleLevel(sGlobeImagerySampler, float3(textureUv, float(rec.layers.y)), 0.0);
}

// 把 own 瓦片逻辑 UV 里的一点换算到 other 瓦片的逻辑 UV; other 的级别不能比 own 更细,
// 经度方向按 other 所在级别的列数回绕, 整数部分用整数算以保证深层级的精度
float2 mapGlobeUvToTile(GlobeTileRecord own, GlobeTileRecord other, float2 uv)
{
    const uint levelDelta = own.info.x - other.info.x;
    const uint mask = (1u << levelDelta) - 1u;
    const float scale = 1.0 / float(1u << levelDelta);

    int deltaX = int(own.info.y >> levelDelta) - int(other.info.y);
    const int deltaY = int(own.info.z >> levelDelta) - int(other.info.z);
    const int columnCount = int(2u << other.info.x);
    if (deltaX > columnCount / 2)
        deltaX -= columnCount;
    else if (deltaX < -(columnCount / 2))
        deltaX += columnCount;

    return float2(
        float(deltaX) + (float(own.info.y & mask) + uv.x) * scale,
        float(deltaY) + (float(own.info.z & mask) + uv.y) * scale
    );
}

// uv 超出本瓦片范围时去采对应方向的邻居, 使共享边两侧用同样的采样点; 没有邻居时退回钳制
float sampleGlobeElevationExtended(GlobeTileRecord rec, float2 uv)
{
    uint direction = 4u;
    if (uv.y < 0.0)
        direction = 0u;
    else if (uv.y > 1.0)
        direction = 1u;
    else if (uv.x < 0.0)
        direction = 2u;
    else if (uv.x > 1.0)
        direction = 3u;

    if (direction != 4u)
    {
        const uint neighborIndex = rec.neighborIndex[direction];
        if (neighborIndex != kGlobeNoNeighbor)
        {
            const GlobeTileRecord neighbor = sGlobeTiles[neighborIndex];
            if (neighbor.layers.y != 0xffffffffu)
                return sampleGlobeElevation(neighbor, mapGlobeUvToTile(rec, neighbor, uv));
        }
    }
    return sampleGlobeElevation(rec, clamp(uv, float2(0.0, 0.0), float2(1.0, 1.0)));
}

// 边或角点上的顶点: 在共享该点的瓦片里取级别最小(最粗)且有高程的那些瓦片的采样均值,
// 都没有高程时返回 false
bool evaluateGlobeBoundaryElevation(uint tileIndex, GlobeTileRecord rec, float2 tileUv, uint gridI, uint gridJ, out float elevation)
{
    const bool onWest = gridI == 0u;
    const bool onEast = gridI == kGlobeGridSegments;
    const bool onNorth = gridJ == 0u;
    const bool onSouth = gridJ == kGlobeGridSegments;
    const bool hasHorizontal = onWest || onEast;
    const bool hasVertical = onNorth || onSouth;
    const uint horizontalDirection = onWest ? 2u : 3u;
    const uint verticalDirection = onNorth ? 0u : 1u;

    uint candidates[4];
    uint candidateCount = 0u;
    candidates[candidateCount++] = tileIndex;

    uint horizontalIndex = kGlobeNoNeighbor;
    uint verticalIndex = kGlobeNoNeighbor;
    if (hasHorizontal)
    {
        horizontalIndex = rec.neighborIndex[horizontalDirection];
        if (horizontalIndex != kGlobeNoNeighbor)
            candidates[candidateCount++] = horizontalIndex;
    }
    if (hasVertical)
    {
        verticalIndex = rec.neighborIndex[verticalDirection];
        if (verticalIndex != kGlobeNoNeighbor)
            candidates[candidateCount++] = verticalIndex;
    }
    // 任一邻居更粗时它本身就覆盖对角位置, 邻居的邻居并不碰到这个角点
    if (hasHorizontal && hasVertical
        && horizontalIndex != kGlobeNoNeighbor && verticalIndex != kGlobeNoNeighbor
        && rec.neighborLevelDelta[horizontalDirection] == 0 && rec.neighborLevelDelta[verticalDirection] == 0)
    {
        uint diagonalIndex = kGlobeNoNeighbor;
        if (horizontalIndex != kGlobeNoNeighbor)
            diagonalIndex = sGlobeTiles[horizontalIndex].neighborIndex[verticalDirection];
        if (diagonalIndex == kGlobeNoNeighbor && verticalIndex != kGlobeNoNeighbor)
            diagonalIndex = sGlobeTiles[verticalIndex].neighborIndex[horizontalDirection];
        if (diagonalIndex != kGlobeNoNeighbor)
            candidates[candidateCount++] = diagonalIndex;
    }

    uint coarsestLevel = 0xffffffffu;
    for (uint i = 0u; i < candidateCount; ++i)
    {
        const GlobeTileRecord candidate = sGlobeTiles[candidates[i]];
        if (candidate.layers.y != 0xffffffffu)
            coarsestLevel = min(coarsestLevel, candidate.info.x);
    }
    if (coarsestLevel == 0xffffffffu)
    {
        elevation = 0.0;
        return false;
    }

    float sum = 0.0;
    uint sampleCount = 0u;
    for (uint j = 0u; j < candidateCount; ++j)
    {
        const GlobeTileRecord candidate = sGlobeTiles[candidates[j]];
        if (candidate.layers.y != 0xffffffffu && candidate.info.x == coarsestLevel)
        {
            sum += sampleGlobeElevation(candidate, mapGlobeUvToTile(rec, candidate, tileUv));
            ++sampleCount;
        }
    }
    elevation = sum / float(sampleCount);
    return true;
}

bool isGlobeGridBoundary(uint gridI, uint gridJ)
{
    return gridI == 0u || gridI == kGlobeGridSegments || gridJ == 0u || gridJ == kGlobeGridSegments;
}

// 沿椭球法线位移, 并用邻近网格点的高程差重算法线; 返回裙边在这个顶点处需要额外加深的米数
float applyGlobeTerrain(uint tileIndex, GlobeTileRecord rec, float2 tileUv, uint gridI, uint gridJ, inout GlobeVertex vertex)
{
    const float step = 1.0 / float(kGlobeGridSegments);
    float elevation = sampleGlobeElevation(rec, tileUv);
    if (isGlobeGridBoundary(gridI, gridJ))
    {
        float boundaryElevation;
        if (evaluateGlobeBoundaryElevation(tileIndex, rec, tileUv, gridI, gridJ, boundaryElevation))
            elevation = boundaryElevation;
    }
    // 借用更粗的祖先数据时, 一个原始数据纹素比网格步长宽 2^levelDelta 倍; 差分步长放大到一个纹素,
    // 否则四个邻居落在同一个双线性格子里, 斜率是常数, 法线会一块一块地发平
    const float normalStep = step * clamp(1.0 / rec.elevationTransform.x, 1.0, 8.0);
    float elevationEast = sampleGlobeElevationExtended(rec, tileUv + float2(normalStep, 0.0));
    float elevationWest = sampleGlobeElevationExtended(rec, tileUv - float2(normalStep, 0.0));
    float elevationSouth = sampleGlobeElevationExtended(rec, tileUv + float2(0.0, normalStep));
    float elevationNorth = sampleGlobeElevationExtended(rec, tileUv - float2(0.0, normalStep));

    elevation *= rec.elevationExaggeration;
    elevationEast *= rec.elevationExaggeration;
    elevationWest *= rec.elevationExaggeration;
    elevationSouth *= rec.elevationExaggeration;
    elevationNorth *= rec.elevationExaggeration;

    const float sinLat0 = rec.trig.z;
    const float cosLat0 = rec.trig.w;
    const float primeVertical = rec.span.z;
    const float meridional = primeVertical * (1.0 - kGlobeEccentricitySq) / (1.0 - kGlobeEccentricitySq * sinLat0 * sinLat0);
    const float eastStep = 2.0 * rec.span.x * primeVertical * cosLat0 * normalStep;
    const float northStep = 2.0 * rec.span.y * meridional * normalStep;
    const float slopeEast = (elevationEast - elevationWest) / max(2.0 * eastStep, 1.0);
    const float slopeNorth = (elevationNorth - elevationSouth) / max(2.0 * northStep, 1.0);

    vertex.offset += vertex.normal * elevation;
    vertex.normal = normalize(vertex.normal - vertex.east * slopeEast - vertex.north * slopeNorth);
    return length(float2(slopeEast, slopeNorth)) * max(eastStep, northStep);
}

GlobeVertex evaluateGlobeVertex(in VSInput vsi, out GlobeTileRecord rec, out float2 tileUv)
{
    uint gridI;
    uint gridJ;
    float skirtScale;
    decodeGlobeGridVertex(vsi.vertexID, gridI, gridJ, skirtScale);

    const uint tileIndex = getGlobeTileIndex(vsi);
    rec = sGlobeTiles[tileIndex];
    tileUv = float2(gridI, gridJ) / float(kGlobeGridSegments);
    GlobeVertex vertex = evaluateGlobeVertex(rec, tileUv.x, tileUv.y);
    const float3 ellipsoidNormal = vertex.normal;
    float terrainSkirt = 0.0;
    if (rec.layers.y != 0xffffffffu)
    {
        terrainSkirt = applyGlobeTerrain(tileIndex, rec, tileUv, gridI, gridJ, vertex);
    }
    else if (isGlobeGridBoundary(gridI, gridJ))
    {
        float boundaryElevation;
        if (evaluateGlobeBoundaryElevation(tileIndex, rec, tileUv, gridI, gridJ, boundaryElevation))
            vertex.offset += vertex.normal * (boundaryElevation * rec.elevationExaggeration);
    }
    vertex.offset -= ellipsoidNormal * ((rec.span.w + terrainSkirt) * skirtScale);
    return vertex;
}

// position 是视图空间位置(见 VERTEX_VIEW_SPACE_POSITION), normal/tangent 是物体(ECEF)空间
VertexGeometry getVertexGeometry(in VSInput vsi)
{
    GlobeTileRecord rec;
    float2 tileUv;
    const GlobeVertex vertex = evaluateGlobeVertex(vsi, rec, tileUv);
    const InstanceData instanceData = sInstanceData[rec.info.w];

    WorldCoord center;
    center.tile = rec.centerTile.xyz;
    center.offset = rec.centerOffset.xyz;
    const float3 positionRWS = calculateRelativeWorldPosition(center, uViewData.cameraOrigin)
        + mul(vertex.offset, instanceData.objectToWorldRS);

    VertexGeometry geo;
    geo.position = mul(positionRWS, uViewData.worldToViewRot);
    geo.normal = vertex.normal;
    geo.tangent = float4(vertex.east, 1.0);
    return geo;
}

float3 getPrevPosition(in VSInput vsi)
{
    GlobeTileRecord rec;
    float2 tileUv;
    const GlobeVertex vertex = evaluateGlobeVertex(vsi, rec, tileUv);
    const InstanceData instanceData = sInstanceData[rec.info.w];

    WorldCoord center;
    center.tile = rec.centerTile.xyz;
    center.offset = rec.centerOffset.xyz;
    const float3 prevPositionRWS = calculateRelativeWorldPosition(center, uViewData.prevCameraOrigin)
        + mul(vertex.offset, float3x3(instanceData.prevObjectToWorld.RSOffset));
    return mul(prevPositionRWS, uViewData.prevWorldToViewRot);
}

// x: 原始高程, y: 高程夸张系数; 高程与 evaluateGlobeVertex 对边界顶点的处理一致
float2 getGlobeMaterialData(in VSInput vsi)
{
    uint gridI;
    uint gridJ;
    float skirtScale;
    decodeGlobeGridVertex(vsi.vertexID, gridI, gridJ, skirtScale);

    const uint tileIndex = getGlobeTileIndex(vsi);
    const GlobeTileRecord rec = sGlobeTiles[tileIndex];
    const float2 tileUv = float2(gridI, gridJ) / float(kGlobeGridSegments);

    float elevation = 0.0;
    if (rec.layers.y != 0xffffffffu)
        elevation = sampleGlobeElevation(rec, tileUv);
    if (isGlobeGridBoundary(gridI, gridJ))
    {
        float boundaryElevation;
        if (evaluateGlobeBoundaryElevation(tileIndex, rec, tileUv, gridI, gridJ, boundaryElevation))
            elevation = boundaryElevation;
    }
    return float2(elevation, rec.elevationExaggeration);
}

extension VSInput
{
    float4 loadColor(uint vertexIndex)
    {
        return float4(1);
    }

    float2 loadTexCoord(uint channel, uint vertexIndex)
    {
        return getGlobeTileUv(this);
    }
}

// 调用方在分支外算好梯度, 这里用 SampleGrad 才能在分支里采样而不违反 WebGPU 的一致控制流要求
float4 sampleGlobeImageryLayer(Texture2DArray<float4> imagery, in float4 transform, in uint slot, in float2 tileUv, in float2 tileUvDdx, in float2 tileUvDdy)
{
    const float2 uv = transform.xy * tileUv + transform.zw;
    return imagery.SampleGrad(sGlobeImagerySampler, float3(uv, float(slot)), transform.xy * tileUvDdx, transform.xy * tileUvDdy);
}

#if MATERIAL_USAGE == MATERIAL_USAGE_GLOBE
float3 sampleGlobeImagery(uint tileIndex, float2 tileUv)
{
    const GlobeTileRecord rec = sGlobeTiles[tileIndex];

    const float2 tileUvDdx = ddx(tileUv);
    const float2 tileUvDdy = ddy(tileUv);
    float3 color = float3(1.0);
    if (rec.layers.x != 0xffffffffu && rec.imageryOpacity.x > 0.0)
    {
        const float4 base = sampleGlobeImageryLayer(sGlobeImagery, rec.imageryTransform, rec.layers.x, tileUv, tileUvDdx, tileUvDdy);
        color = base.rgb * rec.imageryOpacity.x;
    }
    if (rec.overlayLayers.x != 0xffffffffu && rec.imageryOpacity.y > 0.0)
    {
        const float4 overlay = sampleGlobeImageryLayer(sGlobeOverlay0, rec.overlayTransform[0], rec.overlayLayers.x, tileUv, tileUvDdx, tileUvDdy);
        color = lerp(color, overlay.rgb, overlay.a * rec.imageryOpacity.y);
    }
    if (rec.overlayLayers.y != 0xffffffffu && rec.imageryOpacity.z > 0.0)
    {
        const float4 overlay = sampleGlobeImageryLayer(sGlobeOverlay1, rec.overlayTransform[1], rec.overlayLayers.y, tileUv, tileUvDdx, tileUvDdy);
        color = lerp(color, overlay.rgb, overlay.a * rec.imageryOpacity.z);
    }
    if (rec.overlayLayers.z != 0xffffffffu && rec.imageryOpacity.w > 0.0)
    {
        const float4 overlay = sampleGlobeImageryLayer(sGlobeOverlay2, rec.overlayTransform[2], rec.overlayLayers.z, tileUv, tileUvDdx, tileUvDdy);
        color = lerp(color, overlay.rgb, overlay.a * rec.imageryOpacity.w);
    }

    return color;
}
#endif

MaterialOutput makeMaterialOutput(in MaterialInput mi)
{
    return MaterialOutput();
}
