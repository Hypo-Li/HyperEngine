#include "../Common/Binding.slang"

[[vk::binding(0, 2)]] Texture2D<float4> CloudColor;
[[vk::binding(1, 2)]] DepthTexture2D SceneDepth;
[[vk::binding(2, 2)]] Texture2D<float4> CloudNearColor;
[[vk::binding(3, 2)]] Texture2D<float4> CloudDepth;

struct CompositeConstants
{
    float4 viewport;
};
[[vk::push_constant]] CompositeConstants PC;

static const float2 kPositions[3] = { float2(-1, -3), float2(3, 1), float2(-1, 1) };

[shader("vertex")]
float4 VertexMain(uint vertexID : SV_VertexID) : SV_Position
{
    return float4(kPositions[vertexID], 0, 1);
}

[shader("fragment")]
float4 FragmentMain(float4 position : SV_Position) : SV_Target
{
    uint width, height;
    CloudColor.GetDimensions(width, height);
    int2 fullPixel = int2(position.xy);
    float centerDepth = SceneDepth[uint2(fullPixel)].r;
    float sceneDistance = 60000.0;
    if (centerDepth > 0.0)
    {
        float2 uv = (position.xy - PC.viewport.xy) / PC.viewport.zw;
        float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, centerDepth, 1.0);
        float4 view = mul(clip, uViewData.clipToView);
        sceneDistance = min(length(view.xyz / view.w) * 0.001, 60000.0);
    }
    float2 tracePosition = (position.xy - PC.viewport.xy) * 0.5 - 0.5;
    int2 base = int2(floor(tracePosition));
    float2 f = frac(tracePosition);
    float4 sum = float4(0);
    float weightSum = 0;
    float closestDifference = 1e30;
    float4 closestColor = float4(0, 0, 0, 1);
    for (int y = 0; y < 2; ++y)
    {
        for (int x = 0; x < 2; ++x)
        {
            int2 coord = clamp(base + int2(x, y), int2(0), int2(width - 1, height - 1));
            float4 sampleDepth = CloudDepth[uint2(coord)];
            float weight = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
            float depthTolerance = max(1e-6, sampleDepth.z * 0.001);
            bool useNear = sceneDistance < sampleDepth.w && sampleDepth.z <= sceneDistance + depthTolerance;
            float sampleDistance = useNear ? sampleDepth.z : sampleDepth.w;
            float4 sampleColor = useNear ? CloudNearColor[uint2(coord)] : CloudColor[uint2(coord)];
            // If even the near trace extends behind this surface, it cannot be used.
            if (sceneDistance + depthTolerance < sampleDepth.z)
                continue;
            float difference = abs(sceneDistance - sampleDistance);
            if (difference < closestDifference)
            {
                closestDifference = difference;
                closestColor = sampleColor;
            }
            weight *= exp(-difference / max(sceneDistance, 0.001) * 64.0);
            sum += sampleColor * weight;
            weightSum += weight;
        }
    }
    return weightSum > 1e-6 ? sum / weightSum : closestColor;
}
