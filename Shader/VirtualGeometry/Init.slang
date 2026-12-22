#include "Common.slang"

[[vk::binding(0, 2)]]
RWStructuredBuffer<uint> NodeArgsA;

[[vk::binding(1, 2)]]
RWStructuredBuffer<uint> NodeArgsB;

[[vk::binding(2, 2)]]
RWStructuredBuffer<uint> CandidateMeshletArgs;

[[vk::binding(3, 2)]]
RWStructuredBuffer<uint> DrawArgs;

[[vk::binding(4, 2)]] RWStructuredBuffer<uint> OccludedInstanceArgs;
[[vk::binding(5, 2)]] RWStructuredBuffer<uint> OccludedNodeArgs;
[[vk::binding(6, 2)]] RWStructuredBuffer<uint> OccludedMeshletArgs;
[[vk::binding(7, 2)]] RWStructuredBuffer<uint> SWDrawArgs;
[[vk::binding(8, 2)]] RWStructuredBuffer<uint> MaskedArgs;

struct PushConstants
{
    uint argsSlotCount;
    uint postPass;
    uint useMeshShader;
};
[[vk::push_constant]]
PushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint slot = dispatchThreadId.x;
    if (slot < PC.argsSlotCount)
    {
        NodeArgsA[slot * 4u + 0u] = 0u;
        NodeArgsA[slot * 4u + 1u] = 1u;
        NodeArgsA[slot * 4u + 2u] = 1u;
        NodeArgsA[slot * 4u + 3u] = 0u;
        NodeArgsB[slot * 4u + 0u] = 0u;
        NodeArgsB[slot * 4u + 1u] = 1u;
        NodeArgsB[slot * 4u + 2u] = 1u;
        NodeArgsB[slot * 4u + 3u] = 0u;
    }

    if (slot == 0u)
    {
        CandidateMeshletArgs[0] = 0u;
        CandidateMeshletArgs[1] = 1u;
        CandidateMeshletArgs[2] = 1u;
        CandidateMeshletArgs[3] = 0u;

        if (PC.postPass == 0u)
        {
            for (uint i = 0u; i < 4u; ++i)
            {
                OccludedInstanceArgs[i] = (i == 1u || i == 2u) ? 1u : 0u;
                OccludedNodeArgs[i] = (i == 1u || i == 2u) ? 1u : 0u;
                OccludedMeshletArgs[i] = (i == 1u || i == 2u) ? 1u : 0u;
            }
        }
        if (PC.useMeshShader != 0u)
        {
            DrawArgs[4] = PC.postPass != 0u ? min(DrawArgs[0], kMaxVisibleMeshlets) : 0u;
            DrawArgs[0] = 0u;
            DrawArgs[1] = 1u;
            DrawArgs[2] = 1u;
            DrawArgs[3] = 0u;

            DrawArgs[9] = PC.postPass != 0u ? min(DrawArgs[5], kMaxDoubleSidedVisibleMeshlets) : 0u;
            DrawArgs[5] = 0u;
            DrawArgs[6] = 1u;
            DrawArgs[7] = 1u;
            DrawArgs[8] = 0u;
        }
        else
        {
            DrawArgs[4] = PC.postPass != 0u ? min(DrawArgs[1], kMaxVisibleMeshlets) : 0u;
            DrawArgs[0] = kMeshletDrawVertexCount;
            DrawArgs[1] = 0u;
            DrawArgs[2] = 0u;
            DrawArgs[3] = 0u;

            DrawArgs[9] = PC.postPass != 0u ? min(DrawArgs[6], kMaxDoubleSidedVisibleMeshlets) : 0u;
            DrawArgs[5] = kMeshletDrawVertexCount;
            DrawArgs[6] = 0u;
            DrawArgs[7] = 0u;
            DrawArgs[8] = 0u;
        }

        SWDrawArgs[4] = PC.postPass != 0u ? min(SWDrawArgs[3], kMaxVisibleMeshlets) : 0u;
        SWDrawArgs[0] = 0u;
        SWDrawArgs[1] = 1u;
        SWDrawArgs[2] = 1u;
        SWDrawArgs[3] = 0u;

        MaskedArgs[1] = PC.postPass != 0u ? min(MaskedArgs[0], kMaxMaskedVisibleMeshlets) : 0u;
        MaskedArgs[0] = 0u;
        MaskedArgs[2] = 0u;
        MaskedArgs[3] = 0u;
    }
}
