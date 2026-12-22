#if BIN_STAGE == 1
#include "Common.slang"

[[vk::binding(4, 2)]] StructuredBuffer<uint> VGBinFlags;
[[vk::binding(5, 2)]] RWStructuredBuffer<Atomic<uint>> VGBinCounts;
[[vk::binding(6, 2)]] RWStructuredBuffer<uint> VGBinOffsets;
[[vk::binding(7, 2)]] RWStructuredBuffer<Atomic<uint>> VGBinCursors;
[[vk::binding(10, 2)]] RWStructuredBuffer<uint> VGBinIndirectArgs;
[[vk::binding(12, 2)]] RWStructuredBuffer<Atomic<uint>> VGBinAllocation;
#else
#define MESHLET_ACCESS_SET 2
#include "MeshletAccess.slang"

[[vk::binding(0, 2)]] Texture2D<uint> VBuffer;
[[vk::binding(1, 2)]] StructuredBuffer<uint2> VisibleMeshlets;
[[vk::binding(2, 2)]] StructuredBuffer<uint2> VGInstanceMaterialOffsets;
[[vk::binding(3, 2)]] StructuredBuffer<uint> VGMaterialBins;
[[vk::binding(4, 2)]] StructuredBuffer<uint> VGBinFlags;
#if BIN_STAGE == 0
[[vk::binding(5, 2)]] RWStructuredBuffer<Atomic<uint>> VGBinCounts;
#else
[[vk::binding(6, 2)]] StructuredBuffer<uint> VGBinOffsets;
[[vk::binding(7, 2)]] RWStructuredBuffer<Atomic<uint>> VGBinCursors;
[[vk::binding(11, 2)]] RWStructuredBuffer<uint2> VGBinItems;
#endif
#endif

static const uint kBinDispatchStride = 32768u;
static const uint kQuadBinFlag = 1u;
static const uint kInvalidBin = 0xFFFFFFFFu;

struct PushConstants { uint width; uint height; uint binCount; };
[[vk::push_constant]] PushConstants PC;

#if BIN_STAGE != 1
uint pixelBin(uint2 pixel)
{
    if (pixel.x >= PC.width || pixel.y >= PC.height) return kInvalidBin;
    const uint vis = VBuffer.Load(int3(pixel, 0));
    if (vis == 0u) return kInvalidBin;
    const uint2 visible = VisibleMeshlets[(vis >> kVisBufferTriangleBits) - 1u];
    const uint pageBase = getPageBase(visible.y >> 8u);
    const uint4 row5 = loadMeshletRow(pageBase, getPageMeshletCount(pageBase), 5u, visible.y & 255u);
    const uint slot = getTriangleMaterialSlot(pageBase, row5, vis & ((1u << kVisBufferTriangleBits) - 1u));
    const uint2 matRange = VGInstanceMaterialOffsets[visible.x];
    if (slot >= matRange.y) return kInvalidBin;
    const uint bin = VGMaterialBins[matRange.x + slot];
    return bin < PC.binCount ? bin : kInvalidBin;
}
#endif

#if BIN_STAGE == 1
[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID, uint3 groupId : SV_GroupID)
{
    const uint bin = id.x + groupId.y * 32768u * 64u;
    if (bin >= PC.binCount) return;
    const uint count = VGBinCounts[bin].load();
    const uint offset = VGBinAllocation[0].add(count);
    VGBinOffsets[bin] = offset;
    VGBinCursors[bin].store(0u);
    const uint groupSize = (VGBinFlags[bin] & kQuadBinFlag) != 0u ? 16u : 64u;
    const uint groups = (count + groupSize - 1u) / groupSize;
    const uint x = min(groups, kBinDispatchStride);
    VGBinIndirectArgs[bin * 4u] = x;
    VGBinIndirectArgs[bin * 4u + 1u] = groups == 0u ? 1u : (groups + kBinDispatchStride - 1u) / kBinDispatchStride;
    VGBinIndirectArgs[bin * 4u + 2u] = 1u;
    VGBinIndirectArgs[bin * 4u + 3u] = 0u;
}
#else
groupshared Atomic<uint> gVotedBin;
groupshared Atomic<uint> gGroupCount;
groupshared uint gGroupStart;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    if (PC.binCount == 0u) return;
    const uint quadWidth = (PC.width + 1u) / 2u;
    const uint quadHeight = (PC.height + 1u) / 2u;
    const uint index = id.x + groupId.y * kBinDispatchStride * 64u;
    const bool valid = index < quadWidth * quadHeight;
    const uint2 origin = valid ? uint2(index % quadWidth, index / quadWidth) * 2u : uint2(0u);
    uint bins[4];
    for (uint i = 0u; i < 4u; ++i)
        bins[i] = valid ? pixelBin(origin + uint2(i & 1u, i >> 1u)) : kInvalidBin;
    for (uint i = 0u; i < 4u; ++i)
    {
        uint bin = bins[i];
        if (bin != kInvalidBin && (VGBinFlags[bin] & kQuadBinFlag) != 0u)
            for (uint j = 0u; j < i; ++j) if (bins[j] == bin) bin = kInvalidBin;
        while (true)
        {
            if (groupIndex == 0u)
            {
                gVotedBin.store(kInvalidBin);
                gGroupCount.store(0u);
            }
            GroupMemoryBarrierWithGroupSync();

            if (bin != kInvalidBin)
                gVotedBin.min(bin);
            GroupMemoryBarrierWithGroupSync();

            const uint selected = gVotedBin.load();
            if (selected == kInvalidBin) break;

            const bool match = bin == selected;
            uint laneOffset = 0u;
            if (match)
                laneOffset = gGroupCount.add(1u);
            GroupMemoryBarrierWithGroupSync();

            if (groupIndex == 0u)
            {
                const uint groupTotal = gGroupCount.load();
#if BIN_STAGE == 0
                gGroupStart = VGBinCounts[selected].add(groupTotal);
#else
                gGroupStart = VGBinCursors[selected].add(groupTotal);
#endif
            }
            GroupMemoryBarrierWithGroupSync();

#if BIN_STAGE == 2
            if (match)
            {
                const bool quad = (VGBinFlags[selected] & kQuadBinFlag) != 0u;
                VGBinItems[VGBinOffsets[selected] + gGroupStart + laneOffset] = quad ? origin : origin + uint2(i & 1u, i >> 1u);
            }
#endif
            if (match) bin = kInvalidBin;
        }
    }
}
#endif
