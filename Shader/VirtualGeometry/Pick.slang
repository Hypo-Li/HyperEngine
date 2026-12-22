#include "Common.slang"

[[vk::binding(0, 2)]]
Texture2D<uint> VBuffer;

[[vk::binding(1, 2)]]
Texture2D<float> SceneDepth;

[[vk::binding(2, 2)]]
StructuredBuffer<uint2> VisibleMeshlets;

[[vk::binding(3, 2)]]
StructuredBuffer<uint> PickIdByInstance;

struct PushConstants
{
    int2 regionOrigin;
};
[[vk::push_constant]]
PushConstants PC;

struct VSOutput
{
    float4 position : SV_Position;
};

struct FSOutput
{
    uint pickId : SV_Target0;
    float depth : SV_Depth;
};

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
    uint width, height;
    VBuffer.GetDimensions(width, height);
    const int2 scenePixel = int2(input.position.xy) + PC.regionOrigin;
    const bool inBounds = all(scenePixel >= int2(0)) && scenePixel.x < int(width) && scenePixel.y < int(height);
    const int2 safePixel = clamp(scenePixel, int2(0), int2(max(int(width) - 1, 0), max(int(height) - 1, 0)));
    const uint visValue = (inBounds && width > 0u && height > 0u) ? VBuffer.Load(int3(safePixel, 0)) : 0u;
    const uint meshletIndex = visValue >> kVisBufferTriangleBits;

    uint visibleCount, visibleStride;
    VisibleMeshlets.GetDimensions(visibleCount, visibleStride);
    const uint safeIndex = visibleCount > 0u ? min(max(meshletIndex, 1u) - 1u, visibleCount - 1u) : 0u;
    const uint vgSlot = visibleCount > 0u ? VisibleMeshlets[safeIndex].x : 0u;

    uint pickCount, pickStride;
    PickIdByInstance.GetDimensions(pickCount, pickStride);
    const uint safeSlot = pickCount > 0u ? min(vgSlot, pickCount - 1u) : 0u;
    const uint pickId = pickCount > 0u ? PickIdByInstance[safeSlot] : 0u;

    if (!inBounds || meshletIndex == 0u || meshletIndex > visibleCount || vgSlot >= pickCount || pickId == 0u)
        discard;

    FSOutput output;
    output.pickId = pickId;
    output.depth = SceneDepth.Load(int3(safePixel, 0));
    return output;
}
