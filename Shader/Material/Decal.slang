#include <Common/Defines.slang>

#ifndef MATERIAL_DOMAIN
    #define MATERIAL_DOMAIN MATERIAL_DOMAIN_DECAL
#endif

#include <Common/Binding.slang>
#include <Common/VertexPositionOffset.slang>
#include <Common/MaterialIO.slang>
#include <Common/GBufferEncoding.slang>

// 对应 DecalPass 自定义 set1 布局的 binding 1(set1 的 binding 0 固定是 uViewData)
[[vk::binding(1, 1)]]
DepthTexture2D SceneDepthImage;

[[vk::binding(2, 1)]]
// stencil-only 视图, Vulkan 要求 SPIR-V image format 为 Unknown
[format("unknown")]
Texture2D<uint> SceneStencil;

static constexpr uint kNoReceiveDecalStencilBit = 0x02;

[VERTEX_LAYOUT_IMPLEMENTATION]

[MATERIAL_CONSTANTS]
[MATERIAL_RESOURCES]
[MATERIAL_IMPLEMENTATION]

struct VSOutput
{
    float4 svPosition : SV_Position;
};

struct VSStageOutput
{
    VSOutput varyings;
    nointerpolation uint instanceIndex : TEXCOORD0;
};

[shader("vertex")]
VSStageOutput VertexMain(in VSInput input)
{
    const uint instanceIndex = getInstanceIndex(input);
    const InstanceData instanceData = sInstanceData[instanceIndex];
    const float3 positionOS = getVertexGeometry(input).position;

    float4x4 objectToView;
    calculateObjectToView(
        instanceData.objectToWorld,
        uViewData.worldToViewRot,
        uViewData.cameraOrigin,
        objectToView
    );

    VSStageOutput output;
    output.varyings.svPosition = mul(mul(float4(positionOS, 1), objectToView), uViewData.viewToClip);
    output.instanceIndex = instanceIndex;
    return output;
}

struct FSOutput
{
    float4 sceneColor : SV_Target0;
    float4 gbufferA   : SV_Target1;
    float4 gbufferB   : SV_Target2;
    float4 gbufferC   : SV_Target3;
};

[shader("fragment")]
FSOutput FragmentMain(in VSOutput vsout, nointerpolation uint instanceIndex : TEXCOORD0)
{
    const uint2 pixel = uint2(vsout.svPosition.xy);
    const float sceneDepth = SceneDepthImage[pixel].r;
    if (sceneDepth == 0 || (SceneStencil[pixel] & kNoReceiveDecalStencilBit) != 0)
        discard;

    const float2 uv = vsout.svPosition.xy / uViewData.resolution.xy;
    float4 positionVS = mul(float4(uv.x * 2.0 - 1.0, (1.0 - uv.y) * 2.0 - 1.0, sceneDepth, 1), uViewData.clipToView);
    positionVS *= 1.0 / positionVS.w;
    const float3 positionRWS = mul(uViewData.worldToViewRot, positionVS.xyz);

    const InstanceData instanceData = sInstanceData[instanceIndex];
    const float3x4 relativeWorldToObject = calculateRelativeWorldToObject(
        instanceData.worldToObjectRS,
        instanceData.objectToWorld.getTranslation(),
        uViewData.cameraOrigin
    );
    const float3 positionOS = mul(positionRWS, (float3x3)relativeWorldToObject)
        + float3(relativeWorldToObject[0].w, relativeWorldToObject[1].w, relativeWorldToObject[2].w);
    if (any(abs(positionOS) > 1.0))
        discard;

    // 投影沿局部 Y, uv 取 (局部 Z, 局部 X), 对应 UE 按 (X Forward, Y Right, Z Up) 取的 (Z, Y)
    const float3 decalVector = positionOS * 0.5 + 0.5;
    const float2 decalUV = float2(decalVector.z, decalVector.x);
    const float decalFading = saturate(4.0 - 4.0 * abs(decalVector.y * 2.0 - 1.0));

    MaterialInput mi;
    mi.instanceIndex = instanceIndex;
    mi.subInstanceIndex = 0;
    mi.normalWS = normalize(mul(float3(0, -1, 0), instanceData.objectToWorldRot));
    mi.tangentWS = float4(normalize(mul(float3(0, 0, 1), instanceData.objectToWorldRot)), 1.0);
    mi.color = float4(1);
    mi.texCoords[0] = decalUV;
    mi.texCoords[1] = decalUV;
    mi.texCoords[2] = decalUV;
    mi.texCoords[3] = decalUV;
    mi.viewDirWS = mul(uViewData.worldToViewRot, normalize(-positionVS.xyz));
    mi.time = uFrameData.wrappedTime;
    mi.frameIndex = uFrameData.frameIndex;
    mi.positionRWS = float4(positionRWS, -positionVS.z);
    mi.pixelPosition = vsout.svPosition.xyz;
    mi.viewportSize = uViewData.resolution.xy;
    mi.positionWS.tile = uViewData.cameraOrigin.tile;
    mi.positionWS.offset = uViewData.cameraOrigin.offset + positionRWS;
    mi.relativeWorldToObject = relativeWorldToObject;
    mi.twoSidedSign = 1.0;

    MaterialOutput mo = MaterialOutput();
    evaluateMaterial(mi, mo);

    // 切线空间法线 (x, y, z) 映射到贴花局部 (右, 前, 上) = (y, -z, x), 对应 UE TransformTangentNormalToWorld 的 (-z, y, x)
    const float3 normalWS = normalize(mul(float3(mo.normal.y, -mo.normal.z, mo.normal.x), instanceData.objectToWorldRot));
    const float opacity = saturate(mo.opacity) * decalFading;

    FSOutput output;
    output.sceneColor = float4(mo.emissive * getPreExposure(uViewData), opacity);
    output.gbufferA = float4(encodeGBufferNormal(normalWS).xyz, opacity);
    output.gbufferB = float4(mo.metallic, mo.roughness, mo.specular, opacity);
    output.gbufferC = float4(mo.baseColor, opacity);
    return output;
}
