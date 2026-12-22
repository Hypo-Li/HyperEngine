#include "MeshletAccess.slang"

#ifndef VG_SW_64BIT
#define VG_SW_64BIT 1
#endif
#ifndef VG_SW_DEPTH_ONLY
#define VG_SW_DEPTH_ONLY 0
#endif

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<VirtualGeometryInstanceData> VGInstances;

[[vk::binding(1, 2)]]
StructuredBuffer<uint2> VisibleMeshlets;

[[vk::binding(2, 2)]]
StructuredBuffer<uint> SWDrawArgs;

#if VG_SW_64BIT && !VG_SW_DEPTH_ONLY
[[vk::binding(3, 2)]]
RWStructuredBuffer<uint64_t> SWVBuffer;
#else
[[vk::binding(3, 2)]]
RWStructuredBuffer<Atomic<uint>> SWVBuffer;
#endif

struct PushConstants
{
    uint width;
    uint height;
    uint writeId;
    uint pixelCount;
    float depthBias;
    float slopeDepthBias;
};
[[vk::push_constant]]
PushConstants PC;

groupshared int2 gsScreen[256];
groupshared float gsDepth[256];

int edgeFunction(int2 a, int2 b, int2 p)
{
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

[shader("compute")]
[numthreads(128, 1, 1)]
void ComputeMain(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    const uint mainSwCount = min(SWDrawArgs[4], kMaxVisibleMeshlets);
    const uint swCount = min(SWDrawArgs[3], kMaxVisibleMeshlets - mainSwCount);
    if (groupId.x >= swCount)
        return;

    const uint visibleIndex = kMaxVisibleMeshlets - 1u - (mainSwCount + groupId.x);
    const uint2 visible = VisibleMeshlets[visibleIndex];
    const uint pageId = visible.y >> 8u;
    const uint meshletIndex = visible.y & 255u;
    const uint pageBase = getPageBase(pageId);
    const uint meshletCount = getPageMeshletCount(pageBase);
    if (meshletIndex >= meshletCount)
        return;

    const uint4 row0 = loadMeshletRow(pageBase, meshletCount, 0u, meshletIndex);
    const uint4 row1 = loadMeshletRow(pageBase, meshletCount, 1u, meshletIndex);
    const uint vertexCount = min(row0.x & 0x3FFFu, 256u);
    const uint triangleCount = row0.y & 255u;

    const VirtualGeometryInstanceData vgInstance = VGInstances[visible.x];
    const bool anyDoubleSided = (vgInstance.doubleSidedMaterialMaskLo | vgInstance.doubleSidedMaterialMaskHi) != 0u;
    const bool anyMasked = (vgInstance.maskedMaterialMaskLo | vgInstance.maskedMaterialMaskHi) != 0u;
#if VG_SW_DEPTH_ONLY
    const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
#else
    const uint4 row5 = (anyDoubleSided || anyMasked) ? loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex) : uint4(0u);
#endif
    const InstanceData instance = sInstanceData[vgInstance.instanceIndex];
    float4x4 objectToView;
    calculateObjectToView(instance.objectToWorld, uViewData.worldToViewRot, uViewData.cameraOrigin, objectToView);
    const float2 viewportSize = float2(float(PC.width), float(PC.height));

    for (uint v = groupIndex; v < vertexCount; v += 128u)
    {
        const float3 position = decodeVertexPosition(pageBase, row0, row1, v);
        const float4 clip = mul(mul(float4(position, 1.0), objectToView), uViewData.viewToClip);
        const float invW = 1.0 / clip.w;
        const float2 ndc = clip.xy * invW;
        const float2 px = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * viewportSize;
        gsScreen[v] = int2(round(px * 256.0));
        gsDepth[v] = clip.z * invW;
    }

    GroupMemoryBarrierWithGroupSync();

    const int2 maxPixel = int2(int(PC.width) - 1, int(PC.height) - 1);
    for (uint tri = groupIndex; tri < triangleCount; tri += 128u)
    {
        if (anyMasked && isVirtualGeometryMaterialMasked(vgInstance, getTriangleMaterialSlot(pageBase, row5, tri)))
            continue;
        const uint3 triIndices = decodeTriangleVertexIndices(pageBase, row0, row1, tri);
        const uint i0 = triIndices.x;
        const uint i1 = triIndices.y;
        const uint i2 = triIndices.z;

        int2 a = gsScreen[i0];
        int2 b = gsScreen[i1];
        int2 d = gsScreen[i2];

        const int2 loAbs = max((min(a, min(b, d)) - 2 - 128 + 255) >> 8, int2(0, 0));
        const int2 hi = min((max(a, max(b, d)) + 2 - 128) >> 8, maxPixel) - loAbs;
        if (hi.x < 0 || hi.y < 0)
            continue;

        const int2 origin = loAbs * 256;
        a -= origin;
        b -= origin;
        d -= origin;

        int area = edgeFunction(a, b, d);
        if (area == 0)
            continue;

        float za = gsDepth[i0];
        float zb = gsDepth[i1];
        float zd = gsDepth[i2];

        // Y-down screen space: front-facing CCW triangles have negative signed area.
        if (area > 0)
        {
            if (!anyDoubleSided)
                continue;
            const uint matSlot = getTriangleMaterialSlot(pageBase, row5, tri);
            if (!isVirtualGeometryMaterialDoubleSided(vgInstance, matSlot))
                continue;
        }
        else
        {
            const int2 tmp = b;
            b = d;
            d = tmp;
            const float tz = zb;
            zb = zd;
            zd = tz;
            area = -area;
        }

        const int bias0 = abs(d.x - b.x) + abs(d.y - b.y);
        const int bias1 = abs(a.x - d.x) + abs(a.y - d.y);
        const int bias2 = abs(b.x - a.x) + abs(b.y - a.y);
        const int2 p0 = int2(128, 128);
        int rowEdge0 = edgeFunction(b, d, p0) + bias0;
        int rowEdge1 = edgeFunction(d, a, p0) + bias1;
        int rowEdge2 = edgeFunction(a, b, p0) + bias2;
        const int dx0 = (d.y - b.y) * -256;
        const int dy0 = (d.x - b.x) * 256;
        const int dx1 = (a.y - d.y) * -256;
        const int dy1 = (a.x - d.x) * 256;
        const int dx2 = (b.y - a.y) * -256;
        const int dy2 = (b.x - a.x) * 256;
        const float invArea = 1.0 / float(area);
#if VG_SW_DEPTH_ONLY
        const float3 normal = decodeVertexNormal(pageBase, row1, row5, i0);
        const float3 lightDirWS = float3(
            uViewData.worldToViewRot[0].z,
            uViewData.worldToViewRot[1].z,
            uViewData.worldToViewRot[2].z
        );
        const float3 normalWS = normalize(mul(normal, instance.objectToWorldNormalRot));
        const float NoL = abs(dot(normalWS, lightDirWS));
        const float MaxSlopeDepthBias = 1.0;
        const float slope = clamp(abs(NoL) > 0.0 ? sqrt(saturate(1.0 - NoL * NoL)) / NoL : MaxSlopeDepthBias, 0.0, MaxSlopeDepthBias);
        const float triDepthBias = PC.depthBias + PC.slopeDepthBias * slope;
        za += triDepthBias;
        zb += triDepthBias;
        zd += triDepthBias;
#else
        const uint visValue = ((visibleIndex + 1u) << kVisBufferTriangleBits) | tri;
#endif

        for (int y = 0; y <= hi.y; ++y)
        {
            int w0 = rowEdge0;
            int w1 = rowEdge1;
            int w2 = rowEdge2;
            const uint rowBase = uint(loAbs.y + y) * PC.width + uint(loAbs.x);
            for (int x = 0; x <= hi.x; ++x)
            {
                if ((w0 | w1 | w2) >= 0)
                {
                    const float z = (float(w0 - bias0) * za + float(w1 - bias1) * zb + float(w2 - bias2) * zd) * invArea;
#if VG_SW_DEPTH_ONLY
                    const float clampedZ = saturate(z);
                    const uint invZBits = asuint(1.0 - clampedZ);
                    const uint at = rowBase + uint(x);
                    if (invZBits > SWVBuffer[at].load())
                        SWVBuffer[at].max(invZBits);
#else
                    if (z > 0.0)
                    {
                        const uint zBits = asuint(z);
                        const uint at = rowBase + uint(x);
#if VG_SW_64BIT
                        const uint64_t packed = (uint64_t(zBits) << 32) | uint64_t(visValue);
                        if (packed > SWVBuffer[at])
                            InterlockedMax(SWVBuffer[at], packed);
#else
                        if (PC.writeId != 0u)
                        {
                            if (SWVBuffer[at].load() == zBits)
                                SWVBuffer[PC.pixelCount + at].store(visValue);
                        }
                        else if (zBits > SWVBuffer[at].load())
                        {
                            SWVBuffer[at].max(zBits);
                        }
#endif
                    }
#endif
                }
                w0 += dx0;
                w1 += dx1;
                w2 += dx2;
            }
            rowEdge0 += dy0;
            rowEdge1 += dy1;
            rowEdge2 += dy2;
        }
    }
}
