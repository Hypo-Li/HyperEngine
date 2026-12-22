#include <Common/WorldCoordinate.slang>

#ifndef WIREFRAME
    #define WIREFRAME 0
#endif

struct ViewData
{
    float4x4 worldToView;
    float4x4 viewToClip;
    int4 cameraTile;
    float4 cameraOffset;
    float4 terrainSettings;
};
[[vk::binding(0, 0)]]
ConstantBuffer<ViewData> ViewDataBuffer;

struct TileRecord
{
    int4 centerTile;
    float4 centerOffset;
    float4 trig;
    float4 span;
    float4 imageryTransform;
    float4 heightTransform;
    uint4 info;
    uint4 layers;
};
[[vk::binding(1, 0)]]
StructuredBuffer<TileRecord> TileRecords;

[[vk::binding(2, 0)]]
StructuredBuffer<uint> VisibleTiles;

[[vk::binding(3, 0)]]
Texture2DArray<float4> ImageryArray;

[[vk::binding(4, 0)]]
SamplerState ImagerySampler;

[[vk::binding(5, 0)]]
Texture2DArray<float> HeightArray;

[[vk::binding(6, 0)]]
SamplerState HeightSampler;

static const uint kInvalidImageryLayer = 0xffffffffu;

struct PushConstants
{
    uint colorMode;
    float lineBrightness;
};
[[vk::push_constant]]
PushConstants kPushConstants;

static const uint kGridSegments = 32;
static const uint kGridStride = kGridSegments + 1;
static const uint kGridVertexCount = kGridStride * kGridStride;
static const float kEccentricitySq = 0.00669437999014133;
static const float kSemiMajorAxis = 6378137.0;
static const float kHeightSamplesPerEdge = 16.0;

struct TileVertex
{
    float3 offset;
    float3 normal;
    float3 east;
    float3 north;
};

float sinSmall(float x)
{
    const float x2 = x * x;
    return x * (1.0 + x2 * (-1.0 / 6.0 + x2 * (1.0 / 120.0 + x2 * (-1.0 / 5040.0 + x2 * (1.0 / 362880.0 + x2 * (-1.0 / 39916800.0))))));
}

float cosSmall(float x)
{
    const float x2 = x * x;
    return 1.0 + x2 * (-0.5 + x2 * (1.0 / 24.0 + x2 * (-1.0 / 720.0 + x2 * (1.0 / 40320.0 + x2 * (-1.0 / 3628800.0 + x2 * (1.0 / 479001600.0))))));
}

TileVertex evaluateTileVertex(TileRecord rec, float u, float v)
{
    const float sinLon0 = rec.trig.x;
    const float cosLon0 = rec.trig.y;
    const float sinLat0 = rec.trig.z;
    const float cosLat0 = rec.trig.w;
    const float primeVertical = rec.span.z;

    const float dLon = (2.0 * u - 1.0) * rec.span.x;
    const float dLat = (1.0 - 2.0 * v) * rec.span.y;

    const float sinDLon = sinSmall(dLon);
    const float cosDLon = cosSmall(dLon);
    const float sinHalfDLon = sinSmall(0.5 * dLon);
    const float cosHalfDLon = cosSmall(0.5 * dLon);
    const float sinLon = sinLon0 * cosDLon + cosLon0 * sinDLon;
    const float cosLon = cosLon0 * cosDLon - sinLon0 * sinDLon;
    const float sinMidLon = sinLon0 * cosHalfDLon + cosLon0 * sinHalfDLon;
    const float cosMidLon = cosLon0 * cosHalfDLon - sinLon0 * sinHalfDLon;

    const float sinDLat = sinSmall(dLat);
    const float cosDLat = cosSmall(dLat);
    const float sinHalfDLat = sinSmall(0.5 * dLat);
    const float cosHalfDLat = cosSmall(0.5 * dLat);
    const float sinLat = sinLat0 * cosDLat + cosLat0 * sinDLat;
    const float cosLat = cosLat0 * cosDLat - sinLat0 * sinDLat;
    const float sinMidLat = sinLat0 * cosHalfDLat + cosLat0 * sinHalfDLat;
    const float cosMidLat = cosLat0 * cosHalfDLat - sinLat0 * sinHalfDLat;

    const float sqrtU0 = sqrt(1.0 - kEccentricitySq * sinLat0 * sinLat0);
    const float sqrtU = sqrt(1.0 - kEccentricitySq * sinLat * sinLat);
    const float uDiff = kEccentricitySq * sinDLat * (sinLat0 * cosLat + cosLat0 * sinLat);
    const float dN = kSemiMajorAxis * uDiff / (sqrtU * sqrtU0 * (sqrtU0 + sqrtU));

    const float dCosLat = -2.0 * sinMidLat * sinHalfDLat;
    const float dSinLat = 2.0 * cosMidLat * sinHalfDLat;
    const float dCosLon = -2.0 * sinMidLon * sinHalfDLon;
    const float dSinLon = 2.0 * cosMidLon * sinHalfDLon;

    const float rho0 = primeVertical * cosLat0;
    const float dRho = dN * cosLat + primeVertical * dCosLat;
    const float dZ = (1.0 - kEccentricitySq) * (dN * sinLat + primeVertical * dSinLat);

    TileVertex result;
    result.offset = float3(dRho * cosLon + rho0 * dCosLon, dRho * sinLon + rho0 * dSinLon, dZ);
    result.normal = float3(cosLat * cosLon, cosLat * sinLon, sinLat);
    result.east = float3(-sinLon, cosLon, 0.0);
    result.north = float3(-sinLat * cosLon, -sinLat * sinLon, cosLat);
    return result;
}

float sampleHeight(TileRecord rec, float2 tileUv)
{
    if (rec.layers.y == kInvalidImageryLayer)
        return 0.0;

    const float2 heightUv = saturate(rec.heightTransform.xy * tileUv + rec.heightTransform.zw);
    const float2 sampleUv = (0.5 + heightUv * (kHeightSamplesPerEdge - 1.0)) / kHeightSamplesPerEdge;
    return HeightArray.SampleLevel(HeightSampler, float3(sampleUv, float(rec.layers.y)), 0.0);
}

struct Varyings
{
    float4 svPosition : SV_Position;
    float3 normal : TEXCOORD1;
    float2 imageryUv : TEXCOORD2;
    float2 tileUv : TEXCOORD3;
};

struct VSStageOutput
{
    Varyings varyings;
    nointerpolation uint tileIndex : TEXCOORD0;
};

[shader("vertex")]
VSStageOutput VertexMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    const uint tileIndex = VisibleTiles[instanceId];
    const TileRecord rec = TileRecords[tileIndex];

    uint gridI;
    uint gridJ;
    float skirtScale = 0.0;
    if (vertexId < kGridVertexCount)
    {
        gridJ = vertexId / kGridStride;
        gridI = vertexId % kGridStride;
    }
    else
    {
        const uint skirtId = vertexId - kGridVertexCount;
        const uint side = skirtId / kGridStride;
        const uint k = skirtId % kGridStride;
        gridI = (side == 2) ? 0 : ((side == 3) ? kGridSegments : k);
        gridJ = (side == 0) ? 0 : ((side == 1) ? kGridSegments : k);
        skirtScale = 1.0;
    }

    const float2 tileUv = float2(gridI, gridJ) / float(kGridSegments);
    TileVertex vertex = evaluateTileVertex(rec, tileUv.x, tileUv.y);

    const float heightScale = ViewDataBuffer.terrainSettings.x;
    const float height = sampleHeight(rec, tileUv) * heightScale;

    const float uvStep = 1.0 / float(kGridSegments);
    const float dHeightDu = (sampleHeight(rec, tileUv + float2(uvStep, 0.0)) - sampleHeight(rec, tileUv - float2(uvStep, 0.0))) * heightScale / (2.0 * uvStep);
    const float dHeightDv = (sampleHeight(rec, tileUv + float2(0.0, uvStep)) - sampleHeight(rec, tileUv - float2(0.0, uvStep))) * heightScale / (2.0 * uvStep);

    const float sinLat0 = rec.trig.z;
    const float cosLat0 = rec.trig.w;
    const float latitudeFactor = 1.0 - kEccentricitySq * sinLat0 * sinLat0;
    const float meridionalRadius = kSemiMajorAxis * (1.0 - kEccentricitySq) / (latitudeFactor * sqrt(latitudeFactor));
    const float eastMeters = 2.0 * rec.span.x * rec.span.z * cosLat0;
    const float northMeters = 2.0 * rec.span.y * meridionalRadius;
    const float dHeightEast = dHeightDu / max(eastMeters, 1.0);
    const float dHeightNorth = -dHeightDv / max(northMeters, 1.0);

    const float3 terrainNormal = normalize(vertex.normal - dHeightEast * vertex.east - dHeightNorth * vertex.north);

    vertex.offset += vertex.normal * height;
    vertex.offset -= vertex.normal * (rec.span.w * skirtScale);

    WorldCoord center;
    center.tile = rec.centerTile.xyz;
    center.offset = rec.centerOffset.xyz;
    WorldCoord camera;
    camera.tile = ViewDataBuffer.cameraTile.xyz;
    camera.offset = ViewDataBuffer.cameraOffset.xyz;
    const float3 positionRWS = calculateRelativeWorldPosition(center, camera) + vertex.offset;

    const float4 viewSpace = mul(float4(positionRWS, 1.0), ViewDataBuffer.worldToView);

    Varyings output;
    output.svPosition = mul(viewSpace, ViewDataBuffer.viewToClip);
#if WIREFRAME
    output.svPosition.z *= 1.0001;
#endif
    output.normal = terrainNormal;
    output.imageryUv = rec.imageryTransform.xy * tileUv + rec.imageryTransform.zw;
    output.tileUv = tileUv;

    VSStageOutput stageOutput;
    stageOutput.varyings = output;
    stageOutput.tileIndex = tileIndex;
    return stageOutput;
}

float3 hashToColor(uint id)
{
    uint hash = id + 0x9e3779b9u;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;

    float hue = float(hash & 0x00ffffffu) / 16777216.0;
    float3 rgb = saturate(abs(frac(hue + float3(1.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0);
    return lerp(float3(1.0, 1.0, 1.0), rgb, 0.62) * 0.92;
}

static const float kHeightRampMax = 1000.0;
static const float kHeightContourInterval = 50.0;

float3 heightRamp(float t)
{
    const float3 c0 = float3(0.10, 0.20, 0.70);
    const float3 c1 = float3(0.10, 0.70, 0.30);
    const float3 c2 = float3(0.90, 0.85, 0.20);
    const float3 c3 = float3(0.90, 0.20, 0.10);
    const float s = saturate(t) * 3.0;
    if (s < 1.0)
        return lerp(c0, c1, s);
    if (s < 2.0)
        return lerp(c1, c2, s - 1.0);
    return lerp(c2, c3, s - 2.0);
}

[shader("fragment")]
float4 FragmentMain(in Varyings input, nointerpolation uint tileIndex : TEXCOORD0) : SV_Target
{
#if WIREFRAME
    return float4(kPushConstants.lineBrightness.xxx, 1.0);
#else
    const TileRecord rec = TileRecords[tileIndex];
    const bool hasImagery = rec.layers.x != kInvalidImageryLayer;
    const float4 imagery = ImageryArray.Sample(ImagerySampler, float3(input.imageryUv, float(hasImagery ? rec.layers.x : 0u)));

    const bool hasHeight = rec.layers.y != kInvalidImageryLayer;
    const float2 heightUv = saturate(rec.heightTransform.xy * input.tileUv + rec.heightTransform.zw);
    const float2 heightSampleUv = (0.5 + heightUv * (kHeightSamplesPerEdge - 1.0)) / kHeightSamplesPerEdge;
    const float height = HeightArray.Sample(HeightSampler, float3(heightSampleUv, float(hasHeight ? rec.layers.y : 0u)));

    float3 color;
    if (kPushConstants.colorMode == 1)
        color = hashToColor(rec.info.x);
    else if (kPushConstants.colorMode == 2)
        color = normalize(input.normal) * 0.5 + 0.5;
    else if (kPushConstants.colorMode == 3)
        color = hasImagery ? imagery.rgb : float3(0.2, 0.2, 0.2);
    else if (kPushConstants.colorMode == 4)
    {
        const float contour = smoothstep(0.0, 0.06, abs(frac(height / kHeightContourInterval + 0.5) - 0.5));
        color = hasHeight ? heightRamp(height / kHeightRampMax) * (0.55 + 0.45 * contour) : float3(0.2, 0.2, 0.2);
    }
    else
        color = hashToColor(rec.info.x * 83492791u ^ rec.info.y * 73856093u ^ rec.info.z * 19349663u);
    return float4(color, 1.0);
#endif
}
