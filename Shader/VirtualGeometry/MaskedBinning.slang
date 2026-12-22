#include "MeshletAccess.slang"

#ifndef BIN_STAGE
#define BIN_STAGE 0
#endif

[[vk::binding(0, 2)]] StructuredBuffer<uint2> VisibleMeshlets;
[[vk::binding(1, 2)]] StructuredBuffer<uint> MaskedArgs;
[[vk::binding(2, 2)]] StructuredBuffer<uint2> VGInstanceMaterialOffsets;
[[vk::binding(3, 2)]] StructuredBuffer<uint> VGMaterialBins;

#if BIN_STAGE == 0 || BIN_STAGE == 1
[[vk::binding(4, 2)]] RWStructuredBuffer<Atomic<uint>> BinCounts;
#endif
#if BIN_STAGE == 1
[[vk::binding(5, 2)]] RWStructuredBuffer<uint> BinOffsets;
[[vk::binding(6, 2)]] RWStructuredBuffer<uint> BinCursors;
[[vk::binding(7, 2)]] RWStructuredBuffer<uint> BinDrawArgs;
#elif BIN_STAGE == 2
[[vk::binding(6, 2)]] RWStructuredBuffer<Atomic<uint>> BinCursors;
[[vk::binding(10, 2)]] RWStructuredBuffer<uint> BinItems;
#endif

struct PushConstants
{
    uint binCount;
    uint useMeshShader;
};
[[vk::push_constant]]
PushConstants PC;

uint lookupBin(uint2 offsetCount, uint matSlot)
{
    if (matSlot >= offsetCount.y)
        return 0xFFFFFFFFu;
    return VGMaterialBins[offsetCount.x + matSlot];
}

void processMeshletBins(uint visibleIndex, bool scatter)
{
    const uint2 visible = VisibleMeshlets[visibleIndex];
    const uint pageId = visible.y >> 8u;
    const uint meshletIndex = visible.y & 255u;
    const uint pageBase = getPageBase(pageId);
    const uint meshletCount = getPageMeshletCount(pageBase);
    if (meshletIndex >= meshletCount)
        return;

    const uint4 row0 = loadMeshletRow(pageBase, meshletCount, 0u, meshletIndex);
    const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
    const uint triangleCount = row0.y & 255u;
    const uint2 offsetCount = VGInstanceMaterialOffsets[visible.x];

    const uint info = row5.w;
    if ((info & 0xFE000000u) != 0xFE000000u)
    {
        const uint length0 = ((info >> 18u) & 127u) + 1u;
        const uint length1 = (info >> 25u) & 127u;
        const uint b0 = lookupBin(offsetCount, info & 63u);
        const uint b1 = length1 > 0u ? lookupBin(offsetCount, (info >> 6u) & 63u) : 0xFFFFFFFFu;
        const uint b2 = triangleCount > length0 + length1 ? lookupBin(offsetCount, (info >> 12u) & 63u) : 0xFFFFFFFFu;
        if (b0 != 0xFFFFFFFFu)
        {
#if BIN_STAGE == 0
            BinCounts[b0].add(1u);
#elif BIN_STAGE == 2
            BinItems[BinCursors[b0].add(1u)] = visibleIndex;
#endif
        }
        if (b1 != 0xFFFFFFFFu && b1 != b0)
        {
#if BIN_STAGE == 0
            BinCounts[b1].add(1u);
#elif BIN_STAGE == 2
            BinItems[BinCursors[b1].add(1u)] = visibleIndex;
#endif
        }
        if (b2 != 0xFFFFFFFFu && b2 != b0 && b2 != b1)
        {
#if BIN_STAGE == 0
            BinCounts[b2].add(1u);
#elif BIN_STAGE == 2
            BinItems[BinCursors[b2].add(1u)] = visibleIndex;
#endif
        }
    }
    else
    {
        const uint offset = info & 0x7FFFFu;
        const uint count = ((info >> 19u) & 63u) + 1u;
        uint seenMaskLo = 0u;
        uint seenMaskHi = 0u;
        for (uint r = 0u; r < count; ++r)
        {
            const uint slot = (PagePool[pageBase + offset + r] >> 16u) & 63u;
            const uint b = lookupBin(offsetCount, slot);
            if (b == 0xFFFFFFFFu)
                continue;
            if (b < 32u)
            {
                const uint bit = 1u << b;
                if ((seenMaskLo & bit) != 0u)
                    continue;
                seenMaskLo |= bit;
            }
            else if (b < 64u)
            {
                const uint bit = 1u << (b - 32u);
                if ((seenMaskHi & bit) != 0u)
                    continue;
                seenMaskHi |= bit;
            }
#if BIN_STAGE == 0
            BinCounts[b].add(1u);
#elif BIN_STAGE == 2
            BinItems[BinCursors[b].add(1u)] = visibleIndex;
#endif
        }
    }
}

#if BIN_STAGE == 0
[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint mainMaskedCount = min(MaskedArgs[1], kMaxMaskedVisibleMeshlets);
    const uint maskedCount = min(MaskedArgs[0], kMaxMaskedVisibleMeshlets - mainMaskedCount);
    for (uint i = dispatchThreadId.x; i < maskedCount; i += 65536u)
    {
        const uint visibleIndex = kMaxVisibleMeshlets + mainMaskedCount + i;
        processMeshletBins(visibleIndex, false);
    }
}
#elif BIN_STAGE == 1
[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint offset = 0u;
    for (uint b = 0u; b < PC.binCount; ++b)
    {
        const uint count = BinCounts[b].load();
        BinCounts[b].store(0u);
        BinOffsets[b] = offset;
        BinCursors[b] = offset;
        offset += count;

        if (PC.useMeshShader != 0u)
        {
            BinDrawArgs[b * 4u + 0u] = count;
            BinDrawArgs[b * 4u + 1u] = 1u;
            BinDrawArgs[b * 4u + 2u] = 1u;
            BinDrawArgs[b * 4u + 3u] = 0u;
        }
        else
        {
            BinDrawArgs[b * 4u + 0u] = kMeshletDrawVertexCount;
            BinDrawArgs[b * 4u + 1u] = count;
            BinDrawArgs[b * 4u + 2u] = 0u;
            BinDrawArgs[b * 4u + 3u] = 0u;
        }
    }
}
#elif BIN_STAGE == 2
[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint mainMaskedCount = min(MaskedArgs[1], kMaxMaskedVisibleMeshlets);
    const uint maskedCount = min(MaskedArgs[0], kMaxMaskedVisibleMeshlets - mainMaskedCount);
    for (uint i = dispatchThreadId.x; i < maskedCount; i += 65536u)
    {
        const uint visibleIndex = kMaxVisibleMeshlets + mainMaskedCount + i;
        processMeshletBins(visibleIndex, true);
    }
}
#endif
