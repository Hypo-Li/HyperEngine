[[vk::binding(0, 0)]]
Texture2DArray<float4> SrcMip;

[[vk::binding(1, 0)]]
[format("rgba8")]
WTexture2DArray<float4> DstMip;

[[vk::binding(2, 0)]]
StructuredBuffer<uint> UploadedLayers;

struct PushConstants
{
    uint layerCount;
};
[[vk::push_constant]]
PushConstants kPushConstants;

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint dstWidth, dstHeight, dstLayers;
    DstMip.GetDimensions(dstWidth, dstHeight, dstLayers);
    if (dispatchThreadID.x >= dstWidth || dispatchThreadID.y >= dstHeight || dispatchThreadID.z >= kPushConstants.layerCount)
        return;

    uint srcWidth, srcHeight, srcLayers;
    SrcMip.GetDimensions(srcWidth, srcHeight, srcLayers);
    const uint2 maxCoord = uint2(srcWidth - 1u, srcHeight - 1u);
    const uint2 srcBase = dispatchThreadID.xy * 2u;
    const uint layer = UploadedLayers[dispatchThreadID.z];

    const float4 texel00 = SrcMip.Load(int4(int2(min(srcBase, maxCoord)), int(layer), 0));
    const float4 texel10 = SrcMip.Load(int4(int2(min(srcBase + uint2(1u, 0u), maxCoord)), int(layer), 0));
    const float4 texel01 = SrcMip.Load(int4(int2(min(srcBase + uint2(0u, 1u), maxCoord)), int(layer), 0));
    const float4 texel11 = SrcMip.Load(int4(int2(min(srcBase + uint2(1u, 1u), maxCoord)), int(layer), 0));

    DstMip.Store(uint3(dispatchThreadID.xy, layer), (texel00 + texel10 + texel01 + texel11) * 0.25);
}
