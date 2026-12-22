#include <Common/Binding.slang>

// 点标记: 跟 Icon 一样是屏幕空间恒定像素大小的 billboard(见 VisualizationIcon.slang 顶点偏移那套
// 手法), 但没有图标贴图, 直接填满整个方块
struct VisualizationPointInstance
{
    WorldCoord position;
    float size;
    float _pad0[3];
    float4 color;
    uint pickId;
    uint ignoreDepth;
    uint _pad1[2];
};
[[vk::binding(0, 2)]]
StructuredBuffer<VisualizationPointInstance> gInstances;

struct VisualizationShapePushConstants
{
    uint offset;
};
[[vk::push_constant]]
VisualizationShapePushConstants kPushConstants;

static const float2 kQuadCorners[4] = { float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, 1) };

#if VISUALIZATION_PICK
// 片元入口要把 flat 成员单独声明成参数, 原因见 Material/Opaque.slang 里同名位置的注释
struct PointVertexOutput
{
    float4 svPosition : SV_Position;
    nointerpolation uint pickId : TEXCOORD0;
};
#else
struct PointVertexOutput
{
    float4 svPosition : SV_Position;
    float4 color : COLOR0;
};
#endif

[shader("vertex")]
PointVertexOutput VertexMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    VisualizationPointInstance instance = gInstances[kPushConstants.offset + instanceId];

    float3 relativePos = calculateRelativeWorldPosition(instance.position, uViewData.cameraOrigin);
    float3 positionVS = mul(relativePos, uViewData.worldToViewRot);
    // 用不带 TAA 抖动的矩阵, 见 Icon.slang 里同样的注释
    float4 centerClip = mul(float4(positionVS, 1), uViewData.viewToClipUnjittered);

    float2 corner = kQuadCorners[vertexId];
    float2 ndcOffset = corner * instance.size / uViewData.resolution.xy * 2.0;

    PointVertexOutput output;
    output.svPosition = centerClip + float4(ndcOffset * centerClip.w, 0, 0);
    // ignoreDepth: 见 Icon.slang 里同名字段的注释, 排序发生在 CPU 侧 build()
    if (instance.ignoreDepth != 0)
        output.svPosition.z = output.svPosition.w;
#if VISUALIZATION_PICK
    output.pickId = instance.pickId;
#else
    output.color = instance.color;
#endif
    return output;
}

#if VISUALIZATION_PICK
[shader("fragment")]
uint FragmentMain(nointerpolation uint pickId : TEXCOORD0) : SV_Target
{
    return pickId;
}
#else
[shader("fragment")]
float4 FragmentMain(PointVertexOutput input) : SV_Target
{
    return input.color;
}
#endif
