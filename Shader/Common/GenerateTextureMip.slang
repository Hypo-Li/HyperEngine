[[vk::binding(0, 0)]]
Texture2D<float4> SourceTexture;

[[vk::binding(1, 0)]]
SamplerState SourceSampler;

static constexpr float2 kPositions[3] = {
    float2(-1, -3),
    float2( 3,  1),
    float2(-1,  1)
};

[shader("vertex")]
float4 VertexMain(uint vertexID : SV_VertexID) : SV_Position
{
    return float4(kPositions[vertexID], 0, 1);
}

[shader("fragment")]
float4 FragmentMain(float4 position : SV_Position) : SV_Target
{
    uint width, height;
    SourceTexture.GetDimensions(width, height);
    uint2 srcSize = uint2(width, height);
    uint2 dstSize = max(srcSize / 2u, uint2(1, 1));
    float2 uv = position.xy / float2(dstSize);
    bool oddX = width > 1u && (width & 1u) != 0u;
    bool oddY = height > 1u && (height & 1u) != 0u;
    if (!oddX && !oddY)
        return SourceTexture.SampleLevel(SourceSampler, uv, 0.0);

    // 源轴长为 2N+1 时，目标像素 i 覆盖的三个源像素权重之比为 N-i : N : i+1。
    // 将中间像素的权重分给两次等权线性采样，每次覆盖相邻两个像素。
    float2 index = floor(position.xy);
    float2 invSize = 1.0 / float2(srcSize);
    float2 left = (2.0 * index + 1.5 - 2.0 * (float2(dstSize) - index) * invSize) * invSize;
    float2 right = (2.0 * index + 1.5 + 2.0 * (index + 1.0) * invSize) * invSize;
    if (!oddY)
        return (SourceTexture.SampleLevel(SourceSampler, float2(left.x, uv.y), 0.0)
              + SourceTexture.SampleLevel(SourceSampler, float2(right.x, uv.y), 0.0)) * 0.5;
    if (!oddX)
        return (SourceTexture.SampleLevel(SourceSampler, float2(uv.x, left.y), 0.0)
              + SourceTexture.SampleLevel(SourceSampler, float2(uv.x, right.y), 0.0)) * 0.5;

    return (SourceTexture.SampleLevel(SourceSampler, left, 0.0)
          + SourceTexture.SampleLevel(SourceSampler, right, 0.0)
          + SourceTexture.SampleLevel(SourceSampler, float2(left.x, right.y), 0.0)
          + SourceTexture.SampleLevel(SourceSampler, float2(right.x, left.y), 0.0)) * 0.25;
}
