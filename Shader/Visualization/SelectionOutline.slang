[[vk::binding(0, 2)]] Texture2D<uint> SelectionMaskID;
[[vk::binding(1, 2)]] DepthTexture2D SelectionMaskDepth;
[[vk::binding(2, 2)]] DepthTexture2D SceneDepth;

struct OutlineConstants
{
    float2 jitterPixels;
};
[[vk::push_constant]] OutlineConstants PC;

static const float2 kPositions[3] = {
    float2(-1, -3), float2(3, 1), float2(-1, 1)
};

[shader("vertex")]
float4 VertexMain(uint vertexID : SV_VertexID) : SV_Position
{
    return float4(kPositions[vertexID], 0, 1);
}

float sceneDepthAt(int2 pixel)
{
    uint width, height;
    SceneDepth.GetDimensions(width, height);
    float2 samplePosition = float2(pixel) + PC.jitterPixels;
    int2 corner = int2(floor(samplePosition));
    float2 weight = samplePosition - float2(corner);
    int2 hi = int2(width, height) - 1;
    float d00 = SceneDepth[uint2(clamp(corner, int2(0, 0), hi))].r;
    float d10 = SceneDepth[uint2(clamp(corner + int2(1, 0), int2(0, 0), hi))].r;
    float d01 = SceneDepth[uint2(clamp(corner + int2(0, 1), int2(0, 0), hi))].r;
    float d11 = SceneDepth[uint2(clamp(corner + int2(1, 1), int2(0, 0), hi))].r;
    float lo = min(min(d00, d10), min(d01, d11));
    float hiDepth = max(max(d00, d10), max(d01, d11));
    float depth = lerp(lerp(d00, d10, weight.x), lerp(d01, d11, weight.x), weight.y);
    float slope = abs(d10 + d11 - d00 - d01) * 0.5 + abs(d01 + d11 - d00 - d10) * 0.5;
    return hiDepth <= lo * 1.05 ? max(depth - 0.5 * slope, 0.0) : lo;
}

[shader("fragment")]
float4 FragmentMain(float4 position : SV_Position) : SV_Target
{
    uint width, height;
    SelectionMaskID.GetDimensions(width, height);
    int2 pixel = int2(position.xy);
    if (SelectionMaskID.Load(int3(pixel, 0)) != 0)
        discard;

    float nearestDepth = -1.0;
    int2 nearestPixel = pixel;
    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            int2 p = pixel + int2(x, y);
            if (x * x + y * y > 4 || any(p < int2(0, 0)) || any(p >= int2(width, height)))
                continue;
            if (SelectionMaskID.Load(int3(p, 0)) == 0)
                continue;
            float depth = SelectionMaskDepth[uint2(p)].r;
            if (depth > nearestDepth)
            {
                nearestDepth = depth;
                nearestPixel = p;
            }
        }
    }
    if (nearestDepth < 0.0)
        discard;
    bool visible = nearestDepth >= sceneDepthAt(nearestPixel) - 0.00001;
    const float3 selectionColor = float3(235.0 / 255.0, 162.0 / 255.0, 10.0 / 255.0);
    if (visible)
        return float4(selectionColor, 1.0);

    const uint2 halfResPixelPos = uint2(pixel) >> 1u;
    float patternMask = float((halfResPixelPos.x + halfResPixelPos.y) % 2u) * 0.6;
    float lowContrastPatternMask = lerp(0.2, 1.0, patternMask);
    return float4(selectionColor * lowContrastPatternMask, lowContrastPatternMask);
}
