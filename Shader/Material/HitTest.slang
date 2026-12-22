#include <Common/Binding.slang>
#include <Common/VertexPositionOffset.slang>
#include <Common/MaterialIO.slang>

[MATERIAL_CONSTANTS]
[MATERIAL_RESOURCES]
[MATERIAL_IMPLEMENTATION]

[VERTEX_LAYOUT_IMPLEMENTATION]

// HitTestPass(Source/Runtime/Renderer/RenderPass/HitTestPass.cpp)给每个候选单独发一次 draw call
// (不做实例合批——同一次请求的候选数量本来就很小, 不值得为了合批再引入一份跟 sIndices 平行的逐实例
// pickId buffer, 换来绑定层面的复杂度), pickId 直接由这个 push constant 传, 跟 ShadowDepth.slang
// 的 ShadowDepthBiasParams 是同一个惯例
struct HitTestPushConstants
{
    uint pickId;
};
[[vk::push_constant]]
HitTestPushConstants PC;

// MASKED 材质要点中真正不透明的像素才算命中, 跟 ShadowDepth.slang 处理阴影穿帮的理由一样——
// 复用同一套 VSOuput/MaterialInput 拼装, 只在 BLEND_MODE_MASKED 下才会被编译到
#if BLEND_MODE == BLEND_MODE_MASKED

struct VSOuput
{
    float4 svPosition : SV_Position;
#if MATERIAL_USAGE != MATERIAL_USAGE_DEFAULT
    float2 usageData : TEXCOORD10;
#endif
    float3 positionVS : TEXCOORD0;
    float3 normalVS : TEXCOORD1;
    float4 tangentVS : TEXCOORD2;
#if VERTEX_HAS_COLOR
    float4 color : TEXCOORD3;
#endif
#if VERTEX_HAS_TEXCOORD0
    float2 texCoord0 : TEXCOORD4;
#endif
#if VERTEX_HAS_TEXCOORD1
    float2 texCoord1 : TEXCOORD5;
#endif
#if VERTEX_HAS_TEXCOORD2
    float2 texCoord2 : TEXCOORD6;
#endif
#if VERTEX_HAS_TEXCOORD3
    float2 texCoord3 : TEXCOORD7;
#endif
};

// 片元入口要把 flat 成员单独声明成参数: 放进入口接收的结构里, Slang 输出 WGSL 时会在那份结构拷贝上
// 残留没有 location 的 @interpolate(flat), 被 WebGPU 拒绝
struct VSStageOutput
{
    VSOuput varyings;
    nointerpolation uint instanceIndex : TEXCOORD8;
    nointerpolation uint subInstanceIndex : TEXCOORD9;
};

MaterialInput makeMaterialInput(in VSOuput vsout, in uint instanceIndex, in uint subInstanceIndex, in bool isFrontFace)
{
    MaterialInput mi;
#if MATERIAL_USAGE == MATERIAL_USAGE_SPLINE_MESH
    mi.splineDistance = vsout.usageData.x;
    mi.splineNormalizedDistance = vsout.usageData.y;
#elif MATERIAL_USAGE == MATERIAL_USAGE_GLOBE
    mi.globeElevation = vsout.usageData.x;
    mi.globeElevationExaggeration = vsout.usageData.y;
#endif
    mi.instanceIndex = instanceIndex;
    mi.subInstanceIndex = subInstanceIndex;
    mi.twoSidedSign = isFrontFace ? 1.0 : -1.0;
    mi.normalWS = mul(uViewData.worldToViewRot, normalize(vsout.normalVS));
    mi.tangentWS = float4(mul(uViewData.worldToViewRot, normalize(vsout.tangentVS.xyz)), vsout.tangentVS.w);
#if VERTEX_HAS_COLOR
    mi.color = vsout.color;
#else
    mi.color = float4(1);
#endif

#if VERTEX_HAS_TEXCOORD0
    mi.texCoords[0] = vsout.texCoord0;
#else
    mi.texCoords[0] = float2(0, 0);
#endif
#define LAST_TEXCOORD_INDEX 0

#if VERTEX_HAS_TEXCOORD1
    mi.texCoords[1] = vsout.texCoord1;
#undef LAST_TEXCOORD_INDEX
#define LAST_TEXCOORD_INDEX 1
#else
    mi.texCoords[1] = mi.texCoords[LAST_TEXCOORD_INDEX];
#endif

#if VERTEX_HAS_TEXCOORD2
    mi.texCoords[2] = vsout.texCoord2;
#undef LAST_TEXCOORD_INDEX
#define LAST_TEXCOORD_INDEX 2
#else
    mi.texCoords[2] = mi.texCoords[LAST_TEXCOORD_INDEX];
#endif

#if VERTEX_HAS_TEXCOORD3
    mi.texCoords[3] = vsout.texCoord3;
#undef LAST_TEXCOORD_INDEX
#define LAST_TEXCOORD_INDEX 3
#else
    mi.texCoords[3] = mi.texCoords[LAST_TEXCOORD_INDEX];
#endif

    mi.viewDirWS = mul(uViewData.worldToViewRot, normalize(-vsout.positionVS));
    mi.positionRWS = float4(mul(uViewData.worldToViewRot, vsout.positionVS), -vsout.positionVS.z);
    mi.pixelPosition = vsout.svPosition.xyz;
    mi.viewportSize = uViewData.resolution.xy;
    mi.positionWS.tile = uViewData.cameraOrigin.tile;
    mi.positionWS.offset = uViewData.cameraOrigin.offset + mi.positionRWS.xyz;
    mi.relativeWorldToObject = calculateRelativeWorldToObject(
        sInstanceData[instanceIndex].worldToObjectRS,
        sInstanceData[instanceIndex].objectToWorld.getTranslation(),
        uViewData.cameraOrigin
    );
    mi.time = uFrameData.wrappedTime;
    mi.frameIndex = uFrameData.frameIndex;
    return mi;
}

#endif // BLEND_MODE == BLEND_MODE_MASKED

[shader("vertex")]
#if BLEND_MODE == BLEND_MODE_MASKED
VSStageOutput VertexMain(in VSInput input)
#else
float4 VertexMain(in VSInput input) : SV_Position
#endif
{
    uint instanceIndex = getInstanceIndex(input);
    InstanceData instanceData = sInstanceData[instanceIndex];
    const VertexGeometry geo = getVertexGeometry(input);

    float4x4 objectToView;
    calculateObjectToView(
        instanceData.objectToWorld,
        uViewData.worldToViewRot,
        uViewData.cameraOrigin,
        objectToView
    );

#if VERTEX_VIEW_SPACE_POSITION
    float3 positionVS = geo.position;
#else
    float3 positionVS = mul(float4(geo.position, 1), objectToView).xyz;
#endif

    // 跟 ShadowDepth.slang/Opaque.slang 同一套约定: 顶点位置偏移按世界空间方向求值
#if HAS_VPO
    VertexPositionOffsetInput vpoi;
#if VERTEX_VIEW_SPACE_POSITION
    vpoi.positionOS = calculateObjectPositionFromView(
        positionVS,
        uViewData.worldToViewRot,
        instanceData.worldToObjectRS,
        instanceData.objectToWorld.getTranslation(),
        uViewData.cameraOrigin
    );
#else
    vpoi.positionOS = geo.position;
#endif
    vpoi.normalOS = geo.normal;
    vpoi.tangentOS = geo.tangent;
    vpoi.time = uFrameData.wrappedTime;
    vpoi.objectToWorld = instanceData.objectToWorld;
    vpoi.color = input.loadColor(0);
    vpoi.texCoords[0] = input.loadTexCoord(0, 0);
    vpoi.texCoords[1] = input.loadTexCoord(1, 0);
    vpoi.texCoords[2] = input.loadTexCoord(2, 0);
    vpoi.texCoords[3] = input.loadTexCoord(3, 0);
    const float3 positionRWS = mul(uViewData.worldToViewRot, positionVS);
    vpoi.positionRWS = positionRWS;
    vpoi.positionWS = addWorldOffset(uViewData.cameraOrigin, positionRWS);
    positionVS += mul(evaluateVertexPositionOffset(vpoi), uViewData.worldToViewRot);
#endif

    // 不带 TAA 抖动, 结果不随抖动帧号变化
    float4 positionCS = mul(float4(positionVS, 1), uViewData.viewToClipUnjittered);

#if BLEND_MODE == BLEND_MODE_MASKED
    const float3x3 objectToViewRS = mul(instanceData.objectToWorldRS, uViewData.worldToViewRot);
    const float3x3 objectToViewNormalRot = mul(instanceData.objectToWorldNormalRot, uViewData.worldToViewRot);

    VSOuput output;
    output.svPosition = positionCS;
    output.positionVS = positionVS;
    output.normalVS = mul(geo.normal, objectToViewNormalRot);
    output.tangentVS = float4(mul(geo.tangent.xyz, objectToViewRS), geo.tangent.w);
#if VERTEX_HAS_COLOR
    output.color = input.loadColor(0);
#endif
#if VERTEX_HAS_TEXCOORD0
    output.texCoord0 = input.loadTexCoord(0, 0);
#endif
#if VERTEX_HAS_TEXCOORD1
    output.texCoord1 = input.loadTexCoord(1, 0);
#endif
#if VERTEX_HAS_TEXCOORD2
    output.texCoord2 = input.loadTexCoord(2, 0);
#endif
#if VERTEX_HAS_TEXCOORD3
    output.texCoord3 = input.loadTexCoord(3, 0);
#endif

    VSStageOutput stageOutput;
#if MATERIAL_USAGE == MATERIAL_USAGE_SPLINE_MESH
    output.usageData = getSplineMaterialData(input, 0);
#elif MATERIAL_USAGE == MATERIAL_USAGE_GLOBE
    output.usageData = getGlobeMaterialData(input);
#endif
    stageOutput.varyings = output;
    stageOutput.instanceIndex = instanceIndex;
    stageOutput.subInstanceIndex = getSubInstanceIndex(input);
    return stageOutput;
#else
    return positionCS;
#endif
}

[shader("fragment")]
#if BLEND_MODE == BLEND_MODE_MASKED
uint FragmentMain(
    in VSOuput vsout,
    nointerpolation uint instanceIndex : TEXCOORD8,
    nointerpolation uint subInstanceIndex : TEXCOORD9,
    bool isFrontFace : SV_IsFrontFace
) : SV_Target
{
    MaterialInput mi = makeMaterialInput(vsout, instanceIndex, subInstanceIndex, isFrontFace);
    MaterialOutput mo = makeMaterialOutput(mi);
    evaluateMaterial(mi, mo);
    if (mo.opacity < BuiltinAlphaCutoff)
        discard;
    return PC.pickId;
}
#else
uint FragmentMain() : SV_Target
{
    return PC.pickId;
}
#endif
