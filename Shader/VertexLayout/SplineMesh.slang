#pragma once

#include <Common/Binding.slang>
#include <VertexLayout/VertexInput.slang>

[[vk::binding(3, 3)]]
StructuredBuffer<float4> sSplineTable;

#define DRAW_BINDING_COUNT 4

// 跟 hyp::kInvalidSplineIntervalBase(SceneProxyData.h)必须保持一致
static const uint kInvalidSplineIntervalBase = 0xFFFFFFFFu;

// 跟 hyp::kSplineIntervalWordCount(SplineManager.h)必须保持一致
static const uint kSplineIntervalWordCount = 2;

static const float kSplineMinLength = 1.0e-6;

struct SplineInterval
{
    uint headerBase;
    float startDistance;
    float endDistance;
    uint forwardAxis;
    float axisMin;
    float axisMax;
};

// 区间记录占两个 float4: (headerBase, startDistance, endDistance, forwardAxis), (axisMin, axisMax, -, -)
SplineInterval loadSplineInterval(uint base)
{
    const float4 word0 = sSplineTable[base];
    const float4 word1 = sSplineTable[base + 1];

    SplineInterval interval;
    interval.headerBase = asuint(word0.x);
    interval.startDistance = word0.y;
    interval.endDistance = word0.z;
    interval.forwardAxis = asuint(word0.w);
    interval.axisMin = word1.x;
    interval.axisMax = word1.y;
    return interval;
}

struct SplineSlice
{
    float3 position;
    float4 rotation;
    float2 sectionScale;
};

float3 rotateByQuaternion(float4 q, float3 v)
{
    const float3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

// 样条头是 (segmentBase, segmentCount, totalLength, -), 段是 (startDistance, length, sampleBase, sampleCount), 采样占三个 float4: (position, distance), rotation(xyzw), (sectionScale, -, -)
SplineSlice evaluateSplineSlice(uint headerBase, float distance)
{
    const float4 header = sSplineTable[headerBase];
    const uint segmentBase = asuint(header.x);
    const uint segmentCount = asuint(header.y);
    distance = clamp(distance, 0.0, header.z);

    uint low = 0;
    uint high = segmentCount;
    while (high - low > 1)
    {
        const uint mid = (low + high) / 2;
        if (sSplineTable[segmentBase + mid].x <= distance)
            low = mid;
        else
            high = mid;
    }

    const float4 segment = sSplineTable[segmentBase + low];
    const uint sampleBase = asuint(segment.z);
    const uint sampleCount = asuint(segment.w);

    const float t = segment.y > kSplineMinLength ? saturate((distance - segment.x) / segment.y) : 0.0;
    const float samplePosition = t * float(sampleCount - 1);
    const uint sampleIndex = min(uint(floor(samplePosition)), sampleCount - 2);
    const float fraction = samplePosition - float(sampleIndex);

    const uint baseA = sampleBase + sampleIndex * 3;
    const uint baseB = baseA + 3;
    const float4 a0 = sSplineTable[baseA];
    const float4 a1 = sSplineTable[baseA + 1];
    const float4 a2 = sSplineTable[baseA + 2];
    const float4 b0 = sSplineTable[baseB];
    const float4 b1 = sSplineTable[baseB + 1];
    const float4 b2 = sSplineTable[baseB + 2];

    SplineSlice slice;
    slice.position = lerp(a0.xyz, b0.xyz, fraction);
    slice.rotation = normalize(lerp(a1, dot(a1, b1) < 0.0 ? -b1 : b1, fraction));
    slice.sectionScale = lerp(a2.xy, b2.xy, fraction);
    return slice;
}

// 网格坐标 -> 样条标架坐标 (右, 前, 上), 三种前进轴对应的都是行列式为 +1 的旋转
float3 meshToFrame(uint forwardAxis, float3 v)
{
    if (forwardAxis == 0)
        return float3(-v.y, v.x, v.z);
    if (forwardAxis == 2)
        return float3(v.x, v.z, -v.y);
    return v;
}

float getSplineDistance(SplineInterval interval, float3 framePosition)
{
    const float axisRange = interval.axisMax - interval.axisMin;
    const float alpha = axisRange > kSplineMinLength ? (framePosition.y - interval.axisMin) / axisRange : 0.0;
    return lerp(interval.startDistance, interval.endDistance, alpha);
}

// 沿样条的距离及其归一化值。
[ForceInline]
float2 getSplineMaterialData<S : IVertexSource>(S src, uint vertexIndex)
{
    const uint firstIntervalBase = src.loadMeshInstance().splineIntervalBase;
    if (firstIntervalBase == kInvalidSplineIntervalBase)
        return float2(0);

    const uint intervalBase = firstIntervalBase + src.loadSubInstanceIndex() * kSplineIntervalWordCount;
    const SplineInterval interval = loadSplineInterval(intervalBase);
    const float totalLength = sSplineTable[interval.headerBase].z;
    const float distance = clamp(getSplineDistance(interval, meshToFrame(interval.forwardAxis, src.loadPosition(vertexIndex))), 0.0, totalLength);
    return float2(distance, totalLength > kSplineMinLength ? distance / totalLength : 0.0);
}

[ForceInline]
VertexGeometry getVertexGeometry<S : IVertexSource>(S src, uint vertexIndex = 0)
{
    const MeshInstanceData mi = src.loadMeshInstance();
    const float3 position = src.loadPosition(vertexIndex);
    const float3 normal = src.loadNormal(vertexIndex);
    const float4 tangent = src.loadTangent(vertexIndex);

    VertexGeometry geo;
    geo.position = position;
    geo.normal = normal;
    geo.tangent = tangent;

    if (mi.splineIntervalBase == kInvalidSplineIntervalBase)
        return geo;

    const uint intervalBase = mi.splineIntervalBase + src.loadSubInstanceIndex() * kSplineIntervalWordCount;
    const SplineInterval interval = loadSplineInterval(intervalBase);
    const float3 framePosition = meshToFrame(interval.forwardAxis, position);
    const SplineSlice slice = evaluateSplineSlice(interval.headerBase, getSplineDistance(interval, framePosition));

    geo.position = slice.position + rotateByQuaternion(slice.rotation, float3(framePosition.x * slice.sectionScale.x, 0.0, framePosition.z * slice.sectionScale.y));
    geo.normal = normalize(rotateByQuaternion(slice.rotation, meshToFrame(interval.forwardAxis, normal)));
    geo.tangent = float4(rotateByQuaternion(slice.rotation, meshToFrame(interval.forwardAxis, tangent.xyz)), tangent.w);
    return geo;
}

[ForceInline]
float3 getPrevPosition<S : IVertexSource>(S src, uint vertexIndex = 0)
{
    return getVertexGeometry(src, vertexIndex).position;
}

MaterialOutput makeMaterialOutput(in MaterialInput mi)
{
    return MaterialOutput();
}
