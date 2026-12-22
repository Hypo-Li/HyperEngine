#include "GlobalDistanceFieldState.slang"

[[vk::binding(0, 2)]]
RWStructuredBuffer<uint> FreeList;

[[vk::binding(1, 2)]]
RWStructuredBuffer<Atomic<uint>> FreeListAllocator;

[[vk::binding(2, 2)]]
StructuredBuffer<uint> FreeReturnList;

[[vk::binding(3, 2)]]
StructuredBuffer<uint> Control;

struct GlobalDistanceFieldFreeListReturnPushConstants
{
    uint freeReturnCapacity;
};
[[vk::push_constant]]
GlobalDistanceFieldFreeListReturnPushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint count = min(Control[kGlobalDistanceFieldControlFreeReturnCount], PC.freeReturnCapacity);
    if (dispatchThreadId.x >= count)
        return;

    uint lastIndex = FreeListAllocator[0].add(1u);
    FreeList[lastIndex] = FreeReturnList[dispatchThreadId.x];
}
