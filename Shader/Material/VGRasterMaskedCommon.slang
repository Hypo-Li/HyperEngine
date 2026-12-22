#define MESHLET_ACCESS_SET 3
#define MESHLET_ACCESS_PAGEPOOL_BINDING PASS_BINDING(6)
#define MESHLET_ACCESS_PAGETABLE_BINDING PASS_BINDING(7)
#include <VirtualGeometry/MeshletAccess.slang>

[[vk::binding(PASS_BINDING(0), 3)]] StructuredBuffer<VirtualGeometryInstanceData> VGInstances;
[[vk::binding(PASS_BINDING(1), 3)]] StructuredBuffer<uint2> VisibleMeshlets;
[[vk::binding(PASS_BINDING(2), 3)]] StructuredBuffer<uint> BinOffsets;
[[vk::binding(PASS_BINDING(3), 3)]] StructuredBuffer<uint> BinItems;
[[vk::binding(PASS_BINDING(4), 3)]] StructuredBuffer<uint2> VGInstanceMaterialOffsets;
[[vk::binding(PASS_BINDING(5), 3)]] StructuredBuffer<uint> VGMaterialBins;

#ifndef VG_DEPTH_ONLY
#define VG_DEPTH_ONLY 0
#endif

#ifndef VG_MESH_SHADER
#define VG_MESH_SHADER 0
#endif

struct VGRasterMaskedPushConstants
{
    uint binIndex;
#if VG_DEPTH_ONLY
    float depthBias;
    float slopeDepthBias;
#endif
};
[[vk::push_constant]]
VGRasterMaskedPushConstants PC;

struct VGMOutput
{
    float4 svPosition : SV_Position;
    float3 positionVS : TEXCOORD0;
    float3 normalVS : TEXCOORD1;
    float4 tangentVS : TEXCOORD2;
    float4 color : TEXCOORD3;
    float2 texCoord0 : TEXCOORD4;
    float2 texCoord1 : TEXCOORD5;
    float2 texCoord2 : TEXCOORD6;
    float2 texCoord3 : TEXCOORD7;
};

#if !VG_MESH_SHADER
struct VGMStageOutput
{
    VGMOutput varyings;
    nointerpolation uint instanceIndex : TEXCOORD8;
#if !VG_DEPTH_ONLY
    nointerpolation uint visValue : TEXCOORD9;
#endif
};
#else
struct VGMMeshVertexOutput
{
    float4 svPosition : SV_Position;
    float3 positionVS : TEXCOORD0;
    float3 normalVS : TEXCOORD1;
    float4 tangentVS : TEXCOORD2;
    float4 color : TEXCOORD3;
    float2 texCoord0 : TEXCOORD4;
    float2 texCoord1 : TEXCOORD5;
    float2 texCoord2 : TEXCOORD6;
    float2 texCoord3 : TEXCOORD7;
    nointerpolation uint instanceIndex : TEXCOORD8;
#if !VG_DEPTH_ONLY
    nointerpolation uint visibleIndex : TEXCOORD9;
#endif
};

#if !VG_DEPTH_ONLY
struct VGMMeshPrimitiveOutput
{
    uint primId : SV_PrimitiveID;
};
#endif
#endif

uint lookupVGMaterialBin(uint vgInstanceId, uint matSlot)
{
    const uint2 offsetCount = VGInstanceMaterialOffsets[vgInstanceId];
    if (matSlot >= offsetCount.y)
        return 0xFFFFFFFFu;
    return VGMaterialBins[offsetCount.x + matSlot];
}

MaterialInput makeVGMaskedMaterialInput(in VGMOutput vsout, in uint instanceIndex, in bool isFrontFace)
{
    MaterialInput mi;
    mi.instanceIndex = instanceIndex;
    mi.subInstanceIndex = 0u;
    mi.twoSidedSign = isFrontFace ? 1.0 : -1.0;
    mi.normalWS = mul(uViewData.worldToViewRot, normalize(vsout.normalVS));
    mi.tangentWS = float4(mul(uViewData.worldToViewRot, normalize(vsout.tangentVS.xyz)), vsout.tangentVS.w);
    mi.color = vsout.color;
    mi.texCoords[0] = vsout.texCoord0;
    mi.texCoords[1] = vsout.texCoord1;
    mi.texCoords[2] = vsout.texCoord2;
    mi.texCoords[3] = vsout.texCoord3;
    mi.viewDirWS = mul(uViewData.worldToViewRot, normalize(-vsout.positionVS));
    mi.positionRWS = float4(mul(uViewData.worldToViewRot, vsout.positionVS), -vsout.positionVS.z);
    mi.pixelPosition = vsout.svPosition.xyz;
    mi.viewportSize = uViewData.viewport.zw;
    mi.positionWS.tile = uViewData.cameraOrigin.tile;
    mi.positionWS.offset = uViewData.cameraOrigin.offset + mi.positionRWS.xyz;
    mi.time = uFrameData.wrappedTime;
    mi.frameIndex = uFrameData.frameIndex;
    mi.relativeWorldToObject = calculateRelativeWorldToObject(
        sInstanceData[instanceIndex].worldToObjectRS,
        sInstanceData[instanceIndex].objectToWorld.getTranslation(),
        uViewData.cameraOrigin
    );
    return mi;
}

void applyVGOpacityMask(MaterialInput mi)
{
    // 错误材质也会使用此光栅化入口，但没有材质参数。
#if BLEND_MODE == BLEND_MODE_MASKED
    MaterialOutput mo = makeMaterialOutput(mi);
    evaluateMaterial(mi, mo);
    if (mo.opacity < BuiltinAlphaCutoff)
        discard;
#endif
}

float4 applyVGMaskedDepthBias(float4 positionCS, float3 normalWS, float3x3 worldToViewRot)
{
#if VG_DEPTH_ONLY
    positionCS *= 1.0 / positionCS.w;
    const float3 lightDirWS = float3(
        worldToViewRot[0].z,
        worldToViewRot[1].z,
        worldToViewRot[2].z
    );
    const float NoL = abs(dot(normalWS, lightDirWS));
    const float MaxSlopeDepthBias = 1.0;
    const float slope = clamp(abs(NoL) > 0.0 ? sqrt(saturate(1.0 - NoL * NoL)) / NoL : MaxSlopeDepthBias, 0.0, MaxSlopeDepthBias);
    positionCS.z += PC.depthBias + PC.slopeDepthBias * slope;
#endif
    return positionCS;
}

#if !VG_MESH_SHADER
VGMStageOutput makeDegenerateVGMaskedVertex()
{
    VGMStageOutput output;
    output.varyings.svPosition = float4(-2.0, -2.0, -2.0, 1.0);
    output.varyings.positionVS = float3(0.0);
    output.varyings.normalVS = float3(0.0, 0.0, 1.0);
    output.varyings.tangentVS = float4(1.0, 0.0, 0.0, 1.0);
    output.varyings.color = float4(1.0);
    output.varyings.texCoord0 = float2(0.0);
    output.varyings.texCoord1 = float2(0.0);
    output.varyings.texCoord2 = float2(0.0);
    output.varyings.texCoord3 = float2(0.0);
    output.instanceIndex = 0u;
#if !VG_DEPTH_ONLY
    output.visValue = 0u;
#endif
    return output;
}

[shader("vertex")]
VGMStageOutput VertexMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    const uint visibleIndex = BinItems[BinOffsets[PC.binIndex] + instanceId];
    const uint2 visible = VisibleMeshlets[visibleIndex];
    const uint pageId = visible.y >> 8u;
    const uint meshletIndex = visible.y & 255u;
    const uint pageBase = getPageBase(pageId);
    const uint meshletCount = getPageMeshletCount(pageBase);
    if (meshletIndex >= meshletCount)
        return makeDegenerateVGMaskedVertex();

    const uint4 row0 = loadMeshletRow(pageBase, meshletCount, 0u, meshletIndex);
    const uint4 row1 = loadMeshletRow(pageBase, meshletCount, 1u, meshletIndex);
    const uint triangleCount = row0.y & 255u;
    const uint triangle = vertexId / 3u;
    const uint corner = vertexId % 3u;
    if (triangle >= triangleCount)
        return makeDegenerateVGMaskedVertex();

    const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
    if (lookupVGMaterialBin(visible.x, getTriangleMaterialSlot(pageBase, row5, triangle)) != PC.binIndex)
        return makeDegenerateVGMaskedVertex();

    const uint vertex = decodeTriangleVertexIndex(pageBase, row0, row1, triangle, corner);
    const float3 positionOS = decodeVertexPosition(pageBase, row0, row1, vertex);
    const float3 normalOS = decodeVertexNormal(pageBase, row1, row5, vertex);
    const float4 tangentOS = decodeVertexTangent(pageBase, row1, row5, vertex);

    const uint instanceIndex = VGInstances[visible.x].instanceIndex;
    const InstanceData instance = sInstanceData[instanceIndex];
    float4x4 objectToView;
    calculateObjectToView(instance.objectToWorld, uViewData.worldToViewRot, uViewData.cameraOrigin, objectToView);

    const float3 positionVS = mul(float4(positionOS, 1.0), objectToView).xyz;
    const float3 normalWS = normalize(mul(normalOS, instance.objectToWorldNormalRot));
    const float3 normalVS = normalize(mul(normalWS, uViewData.worldToViewRot));
    const float3 tangentWS = normalize(mul(tangentOS.xyz, instance.objectToWorldNormalRot));
    const float3 tangentVS = normalize(mul(tangentWS, uViewData.worldToViewRot));

    float4 positionCS = mul(float4(positionVS, 1.0), uViewData.viewToClip);
    positionCS = applyVGMaskedDepthBias(positionCS, normalWS, uViewData.worldToViewRot);

    VGMStageOutput output;
    output.varyings.svPosition = positionCS;
    output.varyings.positionVS = positionVS;
    output.varyings.normalVS = normalVS;
    output.varyings.tangentVS = float4(tangentVS, tangentOS.w);
    output.varyings.color = decodeVertexColor(pageBase, row0, row1, row5, vertex);
    output.varyings.texCoord0 = decodeVertexTexCoord(pageBase, row0, row1, row5, vertex, 0u);
    output.varyings.texCoord1 = decodeVertexTexCoord(pageBase, row0, row1, row5, vertex, 1u);
    output.varyings.texCoord2 = decodeVertexTexCoord(pageBase, row0, row1, row5, vertex, 2u);
    output.varyings.texCoord3 = decodeVertexTexCoord(pageBase, row0, row1, row5, vertex, 3u);
    output.instanceIndex = instanceIndex;
#if !VG_DEPTH_ONLY
    output.visValue = ((visibleIndex + 1u) << kVisBufferTriangleBits) | triangle;
#endif
    return output;
}

[shader("fragment")]
#if VG_DEPTH_ONLY
void FragmentMain(
    in VGMOutput vsout,
    nointerpolation uint instanceIndex : TEXCOORD8,
    bool isFrontFace : SV_IsFrontFace
)
{
    MaterialInput mi = makeVGMaskedMaterialInput(vsout, instanceIndex, isFrontFace);
    applyVGOpacityMask(mi);
}
#else
uint FragmentMain(
    in VGMOutput vsout,
    nointerpolation uint instanceIndex : TEXCOORD8,
    nointerpolation uint visValue : TEXCOORD9,
    bool isFrontFace : SV_IsFrontFace
) : SV_Target0
{
    MaterialInput mi = makeVGMaskedMaterialInput(vsout, instanceIndex, isFrontFace);
    applyVGOpacityMask(mi);
    return visValue;
}
#endif

#else // VG_MESH_SHADER

[shader("mesh")]
[outputtopology("triangle")]
[numthreads(128, 1, 1)]
void MeshMain(
    uint3 groupId : SV_GroupID,
    uint groupIndex : SV_GroupIndex,
    OutputVertices<VGMMeshVertexOutput, 256> verts,
#if !VG_DEPTH_ONLY
    OutputPrimitives<VGMMeshPrimitiveOutput, 128> prims,
#endif
    OutputIndices<uint3, 128> indices)
{
    const uint visibleIndex = BinItems[BinOffsets[PC.binIndex] + groupId.x];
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
    const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
    const uint vertexCount = min(row0.x & 0x3FFFu, 256u);
    const uint triangleCount = min(row0.y & 255u, 128u);

    SetMeshOutputCounts(vertexCount, triangleCount);

    const uint instanceIndex = VGInstances[visible.x].instanceIndex;
    const InstanceData instance = sInstanceData[instanceIndex];
    float4x4 objectToView;
    calculateObjectToView(instance.objectToWorld, uViewData.worldToViewRot, uViewData.cameraOrigin, objectToView);

    for (uint v = groupIndex; v < vertexCount; v += 128u)
    {
        const float3 positionOS = decodeVertexPosition(pageBase, row0, row1, v);
        const float3 normalOS = decodeVertexNormal(pageBase, row1, row5, v);
        const float4 tangentOS = decodeVertexTangent(pageBase, row1, row5, v);

        const float3 positionVS = mul(float4(positionOS, 1.0), objectToView).xyz;
        const float3 normalWS = normalize(mul(normalOS, instance.objectToWorldNormalRot));
        const float3 normalVS = normalize(mul(normalWS, uViewData.worldToViewRot));
        const float3 tangentWS = normalize(mul(tangentOS.xyz, instance.objectToWorldNormalRot));
        const float3 tangentVS = normalize(mul(tangentWS, uViewData.worldToViewRot));

        float4 positionCS = mul(float4(positionVS, 1.0), uViewData.viewToClip);
        positionCS = applyVGMaskedDepthBias(positionCS, normalWS, uViewData.worldToViewRot);

        verts[v].svPosition = positionCS;
        verts[v].positionVS = positionVS;
        verts[v].normalVS = normalVS;
        verts[v].tangentVS = float4(tangentVS, tangentOS.w);
        verts[v].color = decodeVertexColor(pageBase, row0, row1, row5, v);
        verts[v].texCoord0 = decodeVertexTexCoord(pageBase, row0, row1, row5, v, 0u);
        verts[v].texCoord1 = decodeVertexTexCoord(pageBase, row0, row1, row5, v, 1u);
        verts[v].texCoord2 = decodeVertexTexCoord(pageBase, row0, row1, row5, v, 2u);
        verts[v].texCoord3 = decodeVertexTexCoord(pageBase, row0, row1, row5, v, 3u);
        verts[v].instanceIndex = instanceIndex;
#if !VG_DEPTH_ONLY
        verts[v].visibleIndex = visibleIndex;
#endif
    }

    if (groupIndex < triangleCount)
    {
        if (lookupVGMaterialBin(visible.x, getTriangleMaterialSlot(pageBase, row5, groupIndex)) != PC.binIndex)
            indices[groupIndex] = uint3(0u, 0u, 0u);
        else
            indices[groupIndex] = decodeTriangleVertexIndices(pageBase, row0, row1, groupIndex);
#if !VG_DEPTH_ONLY
        prims[groupIndex].primId = groupIndex;
#endif
    }
}

[shader("fragment")]
#if VG_DEPTH_ONLY
void FragmentMain(
    in VGMMeshVertexOutput input,
    bool isFrontFace : SV_IsFrontFace
)
{
    VGMOutput vsout;
    vsout.svPosition = input.svPosition;
    vsout.positionVS = input.positionVS;
    vsout.normalVS = input.normalVS;
    vsout.tangentVS = input.tangentVS;
    vsout.color = input.color;
    vsout.texCoord0 = input.texCoord0;
    vsout.texCoord1 = input.texCoord1;
    vsout.texCoord2 = input.texCoord2;
    vsout.texCoord3 = input.texCoord3;
    MaterialInput mi = makeVGMaskedMaterialInput(vsout, input.instanceIndex, isFrontFace);
    applyVGOpacityMask(mi);
}
#else
uint FragmentMain(
    in VGMMeshVertexOutput input,
    uint triangleId : SV_PrimitiveID,
    bool isFrontFace : SV_IsFrontFace
) : SV_Target0
{
    VGMOutput vsout;
    vsout.svPosition = input.svPosition;
    vsout.positionVS = input.positionVS;
    vsout.normalVS = input.normalVS;
    vsout.tangentVS = input.tangentVS;
    vsout.color = input.color;
    vsout.texCoord0 = input.texCoord0;
    vsout.texCoord1 = input.texCoord1;
    vsout.texCoord2 = input.texCoord2;
    vsout.texCoord3 = input.texCoord3;
    MaterialInput mi = makeVGMaskedMaterialInput(vsout, input.instanceIndex, isFrontFace);
    applyVGOpacityMask(mi);
    return ((input.visibleIndex + 1u) << kVisBufferTriangleBits) | triangleId;
}
#endif

#endif // VG_MESH_SHADER
