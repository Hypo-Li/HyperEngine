#include "../Common/Binding.slang"

[[vk::binding(0, 2)]] Texture2D<float4> CloudColor;
[[vk::binding(1, 2)]] Texture2D<float4> CloudDepth;
[[vk::binding(2, 2)]] Texture2D<float4> HistoryColor;
[[vk::binding(3, 2)]] Texture2D<float4> HistoryDepth;
[[vk::binding(5, 2)]] Texture2D<float4> CloudNearColor;
[[vk::binding(6, 2)]] Texture2D<float4> HistoryNearColor;
[[vk::binding(7, 2)]] DepthTexture2D SceneDepth;

struct TemporalConstants { uint historyValid; };
[[vk::push_constant]] TemporalConstants PC;

static const float2 kPositions[3] = { float2(-1, -3), float2(3, 1), float2(-1, 1) };

[shader("vertex")]
float4 VertexMain(uint vertexID : SV_VertexID) : SV_Position
{
    return float4(kPositions[vertexID], 0, 1);
}

struct FragmentOutput
{
    float4 color : SV_Target0;
    float4 depth : SV_Target1;
    float4 nearColor : SV_Target2;
};

[shader("fragment")]
FragmentOutput FragmentMain(float4 position : SV_Position)
{
    uint width, height;
    CloudColor.GetDimensions(width, height);
    int2 coord = int2(position.xy);
    int2 traceCoord = min(coord / 2, int2(width - 1, height - 1));
    float4 current = CloudColor[traceCoord];
    float4 depth = CloudDepth[traceCoord];
    FragmentOutput output;
    output.color = current;
    output.depth = depth;
    output.nearColor = CloudNearColor[traceCoord];
    if (PC.historyValid == 0)
        return output;

    uint temporalIndex = uFrameData.frameIndex % 4u;
    uint2 pixelOffset = uint2(temporalIndex % 2u, temporalIndex / 2u);
    if (all(uint2(coord) % 2u == pixelOffset))
        return output;

    // A zero-depth trace belongs only to its selected subpixel. Use the
    // existing pixel's depth to reproject the other subpixels' history.
    float reprojectionDepth = depth.x;
    if (reprojectionDepth <= 0.0)
        reprojectionDepth = HistoryDepth[coord].x;
    if (reprojectionDepth <= 0.0)
        return output;

    float2 fullPosition = min(float2(coord) * 2.0 + 1.0, uViewData.resolution.xy - 0.5);
    float2 uv = fullPosition / uViewData.resolution.xy;
    float4 view = mul(float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.5, 1.0), uViewData.clipToViewUnjittered);
    float3 viewPosition = normalize(view.xyz / view.w) * (reprojectionDepth * 1000.0);
    float3 relativeWorld = mul(uViewData.worldToViewRot, viewPosition)
        + calculateRelativeWorldPosition(uViewData.cameraOrigin, uViewData.prevCameraOrigin);
    float3 previousView = mul(relativeWorld, uViewData.prevWorldToViewRot);
    float4 previousClip = mul(float4(previousView, 1.0), uViewData.prevViewToClipUnjittered);
    if (previousClip.w <= 0.0)
        return output;
    float2 previousUV = previousClip.xy / previousClip.w * float2(0.5, -0.5) + 0.5;
    if (any(previousUV < 0.0) || any(previousUV > 1.0))
        return output;
    uint historyWidth, historyHeight;
    HistoryColor.GetDimensions(historyWidth, historyHeight);
    float2 historyUV = previousUV * uViewData.resolution.xy * 0.5 / float2(historyWidth, historyHeight);
    if (any(historyUV < 0.0) || any(historyUV > 1.0))
        return output;
    int2 historyCoord = clamp(int2(historyUV * float2(historyWidth, historyHeight)), int2(0), int2(historyWidth - 1, historyHeight - 1));
    float4 previousDepth = HistoryDepth[historyCoord];
    float expectedDepth = length(previousView) * 0.001;
    if (previousDepth.x <= 0.0 || abs(previousDepth.x - expectedDepth) > max(0.25, expectedDepth * 0.1))
        return output;
    uint2 sceneCoord = min(uint2(fullPosition), uint2(uViewData.resolution.xy) - 1u);
    float deviceDepth = SceneDepth[sceneCoord + uint2(uViewData.viewport.xy)].r;
    float sceneDistance = 60000.0;
    if (deviceDepth > 0.0)
    {
        float2 sceneUV = (float2(sceneCoord) + 0.5) / uViewData.resolution.xy;
        float4 sceneClip = float4(sceneUV.x * 2.0 - 1.0, 1.0 - sceneUV.y * 2.0, deviceDepth, 1.0);
        float4 scenePosition = mul(sceneClip, uViewData.clipToView);
        sceneDistance = min(length(scenePosition.xyz / scenePosition.w) * 0.001, 60000.0);
    }
    if (min(abs(previousDepth.z - sceneDistance), abs(previousDepth.w - sceneDistance)) > max(0.001, sceneDistance * 0.1))
        return output;
    float4 history = HistoryColor[historyCoord];
    history.rgb *= uViewData.preExposure / max(uViewData.prevPreExposure, 0.0001);
    output.color = history;
    output.nearColor = HistoryNearColor[historyCoord];
    output.nearColor.rgb *= uViewData.preExposure / max(uViewData.prevPreExposure, 0.0001);
    output.depth = previousDepth;
    output.depth.x = reprojectionDepth;
    return output;
}
