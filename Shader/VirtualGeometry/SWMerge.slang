#include "Common.slang"

#ifndef VG_SW_64BIT
#define VG_SW_64BIT 1
#endif
#ifndef VG_SW_DEPTH_ONLY
#define VG_SW_DEPTH_ONLY 0
#endif

#if VG_SW_64BIT && !VG_SW_DEPTH_ONLY
[[vk::binding(0, 2)]]
StructuredBuffer<uint64_t> SWVBuffer;
#else
[[vk::binding(0, 2)]]
StructuredBuffer<uint> SWVBuffer;
#endif

struct PushConstants
{
    uint width;
    uint pixelCount;
    uint originX;
    uint originY;
};
[[vk::push_constant]]
PushConstants PC;

struct VSOutput
{
    float4 position : SV_Position;
};

#if VG_SW_DEPTH_ONLY
struct FSOutput
{
    float depth : SV_Depth;
};
#else
struct FSOutput
{
    uint visValue : SV_Target0;
    float depth : SV_Depth;
};
#endif

[shader("vertex")]
VSOutput VertexMain(uint vertexId : SV_VertexID)
{
    const float2 uv = float2(float((vertexId << 1u) & 2u), float(vertexId & 2u));
    VSOutput output;
    output.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    return output;
}

[shader("fragment")]
FSOutput FragmentMain(VSOutput input)
{
    const uint localX = uint(input.position.x) - PC.originX;
    const uint localY = uint(input.position.y) - PC.originY;
    const uint idx = localY * PC.width + localX;
#if VG_SW_DEPTH_ONLY
    const uint invZBits = SWVBuffer[idx];
    if (invZBits == 0u)
        discard;

    FSOutput output;
    output.depth = 1.0 - asfloat(invZBits);
    return output;
#else
#if VG_SW_64BIT
    const uint64_t packed = SWVBuffer[idx];
    const uint visValue = uint(packed);
    if (visValue == 0u)
        discard;
    const uint zBits = uint(packed >> 32);
#else
    const uint visValue = SWVBuffer[PC.pixelCount + idx];
    if (visValue == 0u)
        discard;
    const uint zBits = SWVBuffer[idx];
#endif

    FSOutput output;
    output.visValue = visValue;
    output.depth = asfloat(zBits);
    return output;
#endif
}
