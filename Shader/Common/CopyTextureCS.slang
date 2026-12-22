[[vk::binding(0, 0)]]
Texture2D<float4> SourceTexture;

[[vk::binding(1, 0)]]
#ifdef DST_FORMAT_RGBA8
[format("rgba8")]
#else
[format("rgba16f")]
#endif
WTexture2D<float4> DestinationTexture;

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint dstWidth;
    uint dstHeight;
    DestinationTexture.GetDimensions(dstWidth, dstHeight);
    if (dispatchThreadID.x >= dstWidth || dispatchThreadID.y >= dstHeight)
        return;

    uint srcWidth;
    uint srcHeight;
    SourceTexture.GetDimensions(srcWidth, srcHeight);
    uint2 srcCoord = min(
        uint2((float2(dispatchThreadID.xy) + 0.5) / float2(dstWidth, dstHeight) * float2(srcWidth, srcHeight)),
        uint2(srcWidth - 1, srcHeight - 1)
    );
    DestinationTexture.Store(dispatchThreadID.xy, SourceTexture[srcCoord]);
}
