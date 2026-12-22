#include "MeshletAccess.slang"

#ifndef VG_DEPTH_ONLY
#define VG_DEPTH_ONLY 0
#endif

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<VirtualGeometryInstanceData> VGInstances;

[[vk::binding(1, 2)]]
StructuredBuffer<uint2> VisibleMeshlets;

[[vk::binding(2, 2)]]
StructuredBuffer<uint> DrawArgs;

#if VG_DEPTH_ONLY
struct DepthBiasPushConstants
{
    float depthBias;
    float slopeDepthBias;
    uint doubleSidedPass;
};
[[vk::push_constant]]
DepthBiasPushConstants PC;
#else
struct RasterPushConstants
{
    uint doubleSidedPass;
};
[[vk::push_constant]]
RasterPushConstants PC;
#endif

struct MeshVertexOutput
{
    float4 position : SV_Position;
#if !VG_DEPTH_ONLY
    nointerpolation uint visibleIndex : TEXCOORD0;
#endif
};

#if !VG_DEPTH_ONLY
struct MeshPrimitiveOutput
{
    uint primId : SV_PrimitiveID;
};
#endif

[shader("mesh")]
[outputtopology("triangle")]
[numthreads(128, 1, 1)]
void MeshMain(
    uint3 groupId : SV_GroupID,
    uint groupIndex : SV_GroupIndex,
    OutputVertices<MeshVertexOutput, 256> verts,
#if !VG_DEPTH_ONLY
    OutputPrimitives<MeshPrimitiveOutput, 128> prims,
#endif
    OutputIndices<uint3, 128> indices)
{
    const uint drawArgsBase = PC.doubleSidedPass != 0u ? 5u : 0u;
    const uint visibleBase = PC.doubleSidedPass != 0u ? (kMaxVisibleMeshlets + kMaxMaskedVisibleMeshlets) : 0u;
    const uint maxCount = PC.doubleSidedPass != 0u ? kMaxDoubleSidedVisibleMeshlets : kMaxVisibleMeshlets;
    const uint mainVisibleCount = min(DrawArgs[drawArgsBase + 4u], maxCount);
    if (groupId.x >= maxCount - mainVisibleCount)
    {
        SetMeshOutputCounts(0, 0);
        return;
    }

    const uint visibleIndex = visibleBase + mainVisibleCount + groupId.x;
    const uint2 visible = VisibleMeshlets[visibleIndex];
    const uint pageId = visible.y >> 8u;
    const uint meshletIndex = visible.y & 255u;
    const uint pageBase = getPageBase(pageId);
    const uint meshletCount = getPageMeshletCount(pageBase);
    if (meshletIndex >= meshletCount)
    {
        SetMeshOutputCounts(0, 0);
        return;
    }

    const uint4 row0 = loadMeshletRow(pageBase, meshletCount, 0u, meshletIndex);
    const uint4 row1 = loadMeshletRow(pageBase, meshletCount, 1u, meshletIndex);
    const uint vertexCount = min(row0.x & 0x3FFFu, 256u);
    const uint triangleCount = min(row0.y & 255u, 128u);

    SetMeshOutputCounts(vertexCount, triangleCount);

    const VirtualGeometryInstanceData vgInstance = VGInstances[visible.x];
    const bool anyMasked = (vgInstance.maskedMaterialMaskLo | vgInstance.maskedMaterialMaskHi) != 0u;
    const InstanceData instance = sInstanceData[vgInstance.instanceIndex];
    float4x4 objectToView;
    calculateObjectToView(instance.objectToWorld, uViewData.worldToViewRot, uViewData.cameraOrigin, objectToView);

#if VG_DEPTH_ONLY
    const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
    const float3 lightDirWS = float3(
        uViewData.worldToViewRot[0].z,
        uViewData.worldToViewRot[1].z,
        uViewData.worldToViewRot[2].z
    );
#else
    const uint4 row5 = anyMasked ? loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex) : uint4(0u);
#endif

    for (uint v = groupIndex; v < vertexCount; v += 128u)
    {
        const float3 position = decodeVertexPosition(pageBase, row0, row1, v);
        float4 positionCS = mul(mul(float4(position, 1.0), objectToView), uViewData.viewToClip);
#if VG_DEPTH_ONLY
        positionCS *= 1.0 / positionCS.w;
        const float3 normal = decodeVertexNormal(pageBase, row1, row5, v);
        const float3 normalWS = normalize(mul(normal, instance.objectToWorldNormalRot));
        const float NoL = abs(dot(normalWS, lightDirWS));
        const float MaxSlopeDepthBias = 1.0;
        const float slope = clamp(abs(NoL) > 0.0 ? sqrt(saturate(1.0 - NoL * NoL)) / NoL : MaxSlopeDepthBias, 0.0, MaxSlopeDepthBias);
        positionCS.z += PC.depthBias + PC.slopeDepthBias * slope;
#endif
        verts[v].position = positionCS;
#if !VG_DEPTH_ONLY
        verts[v].visibleIndex = visibleIndex;
#endif
    }

    if (groupIndex < triangleCount)
    {
        if (anyMasked && isVirtualGeometryMaterialMasked(vgInstance, getTriangleMaterialSlot(pageBase, row5, groupIndex)))
            indices[groupIndex] = uint3(0u, 0u, 0u);
        else
            indices[groupIndex] = decodeTriangleVertexIndices(pageBase, row0, row1, groupIndex);
#if !VG_DEPTH_ONLY
        prims[groupIndex].primId = groupIndex;
#endif
    }
}

#if VG_DEPTH_ONLY
[shader("fragment")]
void FragmentMain()
{
}
#else
[shader("fragment")]
uint FragmentMain(MeshVertexOutput input, uint triangleId : SV_PrimitiveID) : SV_Target0
{
    return ((input.visibleIndex + 1u) << kVisBufferTriangleBits) | triangleId;
}
#endif
