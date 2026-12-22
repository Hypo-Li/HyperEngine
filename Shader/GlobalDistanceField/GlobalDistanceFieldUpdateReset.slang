// 三种模式: 0 = 清零计数器与 indirect 参数; 1 = 在 0 的基础上把 CPU 上传的 cascade 状态拷进持久状态表;
// 2 = 把整个页表区间初始化成"无 brick"
#include "../Common/Binding.slang"
#include "GlobalDistanceFieldState.slang"

[[vk::binding(0, 2)]]
RWStructuredBuffer<uint> GdfState;

[[vk::binding(1, 2)]]
RWStructuredBuffer<Atomic<uint>> Control;

[[vk::binding(1, 3)]]
StructuredBuffer<uint> sIndices;

struct GlobalDistanceFieldUpdateResetPushConstants
{
    uint mode;
};
[[vk::push_constant]]
GlobalDistanceFieldUpdateResetPushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint index = dispatchThreadId.x;

    if (PC.mode == 2u)
    {
        if (index < kGlobalDistanceFieldCascadeStateOffset)
            GdfState[index] = kInvalidSparseBrickIndex;
        return;
    }

    if (index < kGlobalDistanceFieldControlWordCount)
    {
        bool isArgYZ = index == kGlobalDistanceFieldControlCullTileArgs + 1u || index == kGlobalDistanceFieldControlCullTileArgs + 2u
            || index == kGlobalDistanceFieldControlCellTileArgs + 1u || index == kGlobalDistanceFieldControlCellTileArgs + 2u
            || index == kGlobalDistanceFieldControlComposeArgs + 1u || index == kGlobalDistanceFieldControlComposeArgs + 2u;
        Control[index].store(isArgYZ ? 1u : 0u);
    }

    uint stateWordCount = uint(kGlobalDistanceFieldCascadeCount) * kGlobalDistanceFieldCascadeStateWordCount;
    if (PC.mode == 1u && index < stateWordCount)
        GdfState[kGlobalDistanceFieldCascadeStateOffset + index] = sIndices[index];
}
