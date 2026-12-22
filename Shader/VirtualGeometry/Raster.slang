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

struct VSOutput
{
    float4 position : SV_Position;
#if !VG_DEPTH_ONLY
    nointerpolation uint visValue : TEXCOORD0;
#endif
};

VSOutput makeDegenerateVertex()
{
    VSOutput output;
    output.position = float4(-2.0, -2.0, -2.0, 1.0);
#if !VG_DEPTH_ONLY
    output.visValue = 0u;
#endif
    return output;
}

[shader("vertex")]
VSOutput VertexMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    const uint drawArgsBase = PC.doubleSidedPass != 0u ? 5u : 0u;
    const uint visibleBase = PC.doubleSidedPass != 0u ? (kMaxVisibleMeshlets + kMaxMaskedVisibleMeshlets) : 0u;
    const uint maxCount = PC.doubleSidedPass != 0u ? kMaxDoubleSidedVisibleMeshlets : kMaxVisibleMeshlets;
    const uint mainVisibleCount = min(DrawArgs[drawArgsBase + 4u], maxCount);
    if (instanceId >= maxCount - mainVisibleCount)
        return makeDegenerateVertex();

    const uint visibleIndex = visibleBase + mainVisibleCount + instanceId;
    const uint2 visible = VisibleMeshlets[visibleIndex];
    const uint pageId = visible.y >> 8u;
    const uint meshletIndex = visible.y & 255u;
    const uint pageBase = getPageBase(pageId);
    const uint meshletCount = getPageMeshletCount(pageBase);

    const uint triangle = vertexId / 3u;
    const uint corner = vertexId % 3u;
    if (meshletIndex >= meshletCount)
        return makeDegenerateVertex();

    const uint4 row0 = loadMeshletRow(pageBase, meshletCount, 0u, meshletIndex);
    const uint4 row1 = loadMeshletRow(pageBase, meshletCount, 1u, meshletIndex);
    const uint triangleCount = row0.y & 255u;
    if (triangle >= triangleCount)
        return makeDegenerateVertex();

    const VirtualGeometryInstanceData vgInstance = VGInstances[visible.x];
    if ((vgInstance.maskedMaterialMaskLo | vgInstance.maskedMaterialMaskHi) != 0u)
    {
        const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
        if (isVirtualGeometryMaterialMasked(vgInstance, getTriangleMaterialSlot(pageBase, row5, triangle)))
            return makeDegenerateVertex();
    }

    const uint vertex = decodeTriangleVertexIndex(pageBase, row0, row1, triangle, corner);
    const float3 position = decodeVertexPosition(pageBase, row0, row1, vertex);

    const InstanceData instance = sInstanceData[vgInstance.instanceIndex];
    float4x4 objectToView;
    calculateObjectToView(instance.objectToWorld, uViewData.worldToViewRot, uViewData.cameraOrigin, objectToView);

    VSOutput output;
    float4 positionCS = mul(mul(float4(position, 1.0), objectToView), uViewData.viewToClip);
#if VG_DEPTH_ONLY
    positionCS *= 1.0 / positionCS.w;
    const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
    const float3 normal = decodeVertexNormal(pageBase, row1, row5, vertex);
    const float3 lightDirWS = float3(
        uViewData.worldToViewRot[0].z,
        uViewData.worldToViewRot[1].z,
        uViewData.worldToViewRot[2].z
    );
    const float3 normalWS = normalize(mul(normal, instance.objectToWorldNormalRot));
    const float NoL = abs(dot(normalWS, lightDirWS));
    const float MaxSlopeDepthBias = 1.0;
    const float slope = clamp(abs(NoL) > 0.0 ? sqrt(saturate(1.0 - NoL * NoL)) / NoL : MaxSlopeDepthBias, 0.0, MaxSlopeDepthBias);
    positionCS.z += PC.depthBias + PC.slopeDepthBias * slope;
    output.position = positionCS;
#else
    output.position = positionCS;
    output.visValue = ((visibleIndex + 1u) << kVisBufferTriangleBits) | triangle;
#endif
    return output;
}

#if VG_DEPTH_ONLY
[shader("fragment")]
void FragmentMain()
{
}
#else
[shader("fragment")]
uint FragmentMain(VSOutput input) : SV_Target0
{
    return input.visValue;
}
#endif
