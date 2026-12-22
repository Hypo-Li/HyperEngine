#include <Common/Binding.slang>

// 世界空间线段——两个端点各自独立换算(不是先算中心再展开), 不需要 billboard
struct VisualizationLineInstance
{
    WorldCoord start;
    WorldCoord end;
    float4 color;
    uint pickId;
    uint ignoreDepth;
    uint _pad0[2];
};
[[vk::binding(0, 2)]]
StructuredBuffer<VisualizationLineInstance> gInstances;

struct VisualizationShapePushConstants
{
    uint offset;
};
[[vk::push_constant]]
VisualizationShapePushConstants kPushConstants;

#if VISUALIZATION_PICK
// 片元入口要把 flat 成员单独声明成参数, 原因见 Material/Opaque.slang 里同名位置的注释
struct LineVertexOutput
{
    float4 svPosition : SV_Position;
    nointerpolation uint pickId : TEXCOORD0;
};
#else
struct LineVertexOutput
{
    float4 svPosition : SV_Position;
    float4 color : COLOR0;
};
#endif

[shader("vertex")]
LineVertexOutput VertexMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    VisualizationLineInstance instance = gInstances[kPushConstants.offset + instanceId];
    WorldCoord endpoint = vertexId == 0 ? instance.start : instance.end;

    float3 relativePos = calculateRelativeWorldPosition(endpoint, uViewData.cameraOrigin);
    float3 positionVS = mul(relativePos, uViewData.worldToViewRot);

    LineVertexOutput output;
    // 用不带 TAA 抖动的矩阵, 见 Icon.slang 里同样的注释
    output.svPosition = mul(float4(positionVS, 1), uViewData.viewToClipUnjittered);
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
float4 FragmentMain(LineVertexOutput input) : SV_Target
{
    return input.color;
}
#endif
