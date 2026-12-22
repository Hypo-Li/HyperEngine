#include "Common.slang"

[[vk::binding(0, 2)]] Texture2D<uint> VBuffer;
[[vk::binding(1, 2)]] StructuredBuffer<uint2> VisibleMeshlets;
[[vk::binding(2, 2)]] StructuredBuffer<VirtualGeometryInstanceData> VGInstances;

struct PushConstants { uint targetReceiveDecal; };
[[vk::push_constant]] PushConstants PC;

struct VSOutput { float4 position : SV_Position; };

[shader("vertex")]
VSOutput VertexMain(uint vertexId : SV_VertexID)
{
    const float2 uv = float2(float((vertexId << 1u) & 2u), float(vertexId & 2u));
    VSOutput output;
    output.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    return output;
}

[shader("fragment")]
void FragmentMain(VSOutput input)
{
    uint width, height;
    VBuffer.GetDimensions(width, height);
    const int2 p = int2(input.position.xy);
    const bool inBounds = all(p >= int2(0)) && p.x < int(width) && p.y < int(height);
    const uint vis = VBuffer.Load(int3(clamp(p, int2(0), int2(max(int(width) - 1, 0), max(int(height) - 1, 0))), 0));
    const uint meshletIndex = vis >> kVisBufferTriangleBits;
    uint visibleCount, visibleStride;
    VisibleMeshlets.GetDimensions(visibleCount, visibleStride);
    const uint safeIndex = visibleCount > 0u ? min(max(meshletIndex, 1u) - 1u, visibleCount - 1u) : 0u;
    const uint slot = visibleCount > 0u ? VisibleMeshlets[safeIndex].x : 0u;
    uint instanceCount, instanceStride;
    VGInstances.GetDimensions(instanceCount, instanceStride);
    const uint safeSlot = instanceCount > 0u ? min(slot, instanceCount - 1u) : 0u;
    const uint flags = instanceCount > 0u ? VGInstances[safeSlot].flags : 0u;
    const bool receives = (flags & kVGInstanceFlagReceiveDecals) != 0u;
    if (!inBounds || meshletIndex == 0u || meshletIndex > visibleCount || slot >= instanceCount || receives != (PC.targetReceiveDecal != 0u))
        discard;
}
