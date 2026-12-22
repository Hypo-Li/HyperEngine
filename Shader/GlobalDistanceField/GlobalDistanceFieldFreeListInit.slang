#include "GlobalDistanceFieldState.slang"

[[vk::binding(0, 2)]]
RWStructuredBuffer<uint> FreeList;

[[vk::binding(1, 2)]]
RWStructuredBuffer<Atomic<uint>> FreeListAllocator;

struct GlobalDistanceFieldFreeListInitPushConstants
{
    uint capacity;
};
[[vk::push_constant]]
GlobalDistanceFieldFreeListInitPushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint index = dispatchThreadId.x;
    if (index < PC.capacity)
        FreeList[index] = PC.capacity - 1u - index;

    if (index == 0u)
        FreeListAllocator[0].store(PC.capacity);
}
