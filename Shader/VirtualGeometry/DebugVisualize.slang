#include "MeshletAccess.slang"

[[vk::binding(0, 2)]]
Texture2D<uint> VBuffer;

[[vk::binding(1, 2)]]
StructuredBuffer<uint2> VisibleMeshlets;

static const uint kModeMeshlet = 0;
static const uint kModeTriangle = 1;
static const uint kModeLodError = 2;

struct PushConstants
{
    uint mode;
};
[[vk::push_constant]]
PushConstants PC;

struct VSOutput
{
    float4 position : SV_Position;
};

[shader("vertex")]
VSOutput VertexMain(uint vertexId : SV_VertexID)
{
    const float2 uv = float2(float((vertexId << 1u) & 2u), float(vertexId & 2u));
    VSOutput output;
    output.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    return output;
}

float3 hashColor(uint value)
{
    uint h = value * 2654435761u;
    h ^= h >> 15u;
    h *= 2246822519u;
    h ^= h >> 13u;
    return float3(float(h & 255u), float((h >> 8u) & 255u), float((h >> 16u) & 255u)) / 255.0 * 0.75 + 0.25;
}

float3 heatColor(float t)
{
    return saturate(float3(2.0 * t, 2.0 - abs(4.0 * t - 2.0), 2.0 - 2.0 * t));
}

[shader("fragment")]
float4 FragmentMain(VSOutput input) : SV_Target0
{
    const uint vis = VBuffer.Load(int3(int2(input.position.xy), 0));

    float3 color = float3(0.0, 0.0, 0.0);
    if (vis != 0u)
    {
        const uint visibleIndex = (vis >> kVisBufferTriangleBits) - 1u;
        const uint triangle = vis & ((1u << kVisBufferTriangleBits) - 1u);
        const uint2 visible = VisibleMeshlets[visibleIndex];

        if (PC.mode == kModeMeshlet)
        {
            color = hashColor(visible.y ^ (visible.x * 0x9E3779B1u));
        }
        else if (PC.mode == kModeTriangle)
        {
            color = hashColor((visible.y ^ (visible.x * 0x9E3779B1u)) * 128u + triangle);
        }
        else
        {
            const uint pageBase = getPageBase(visible.y >> 8u);
            const uint meshletCount = getPageMeshletCount(pageBase);
            const uint4 row3 = loadMeshletRow(pageBase, meshletCount, 3u, visible.y & 255u);
            const float lodError = decodeFloat16(row3.w & 0xFFFFu);
            color = heatColor(saturate(log2(lodError * 1024.0 + 1.0) / 8.0));
        }
    }
    else
    {
        discard;
    }

    return float4(color, 1.0);
}
