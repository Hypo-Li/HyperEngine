#include "Common.slang"

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<VirtualGeometryInstanceData> VGInstances;

[[vk::binding(1, 2)]]
StructuredBuffer<VirtualGeometryMeshData> VGMeshes;

[[vk::binding(2, 2)]]
RWStructuredBuffer<uint2> NodeQueue;

[[vk::binding(3, 2)]]
RWStructuredBuffer<Atomic<uint>> NodeArgs;

[[vk::binding(4, 2)]] Texture2D<float2> HZB;
[[vk::binding(5, 2)]] ConstantBuffer<OcclusionParams> Occlusion;
[[vk::binding(6, 2)]] RWStructuredBuffer<uint> OccludedInstances;
[[vk::binding(7, 2)]] RWStructuredBuffer<Atomic<uint>> OccludedInstanceArgs;

struct PushConstants
{
    uint instanceSlotCount;
};
[[vk::push_constant]]
PushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const bool firstPass = (Occlusion.flags & kOcclusionFlagFirstPass) != 0u;
    const uint inputIndex = dispatchThreadId.x;
    const uint count = firstPass ? PC.instanceSlotCount : min(OccludedInstanceArgs[3].load(), PC.instanceSlotCount);
    if (inputIndex >= count)
        return;
    const uint slot = firstPass ? inputIndex : OccludedInstances[inputIndex];

    const VirtualGeometryInstanceData vgInstance = VGInstances[slot];
    if (vgInstance.instanceIndex == kInvalidInstanceIndex)
        return;
    if ((vgInstance.flags & Occlusion.requiredInstanceFlags) != Occlusion.requiredInstanceFlags)
        return;

    const InstanceData instance = sInstanceData[vgInstance.instanceIndex];
    if ((instance.flags & InstanceFlags::Visible) == InstanceFlags::None)
        return;

    const VirtualGeometryMeshData mesh = VGMeshes[vgInstance.meshIndex];
    const ViewSpaceInstance viewSpaceInstance = makeViewSpaceInstance(instance);
    const bool depthClamp = (Occlusion.flags & kOcclusionFlagDepthClamp) != 0u;
    const float3 centerVS = mul(float4(mesh.boundsOrigin, 1.0), viewSpaceInstance.objectToView).xyz;
    if (!isSphereVisible(centerVS, mesh.boundsRadius * viewSpaceInstance.maxScale, depthClamp))
        return;

    if (isInstanceBoundsOccluded(instance, mesh.boundsOrigin, mesh.boundsRadius, HZB, Occlusion))
    {
        if (firstPass)
        {
            const uint pending = OccludedInstanceArgs[3].add(1u);
            if (pending < PC.instanceSlotCount)
            {
                OccludedInstances[pending] = slot;
                OccludedInstanceArgs[0].max((pending + 64u) / 64u);
            }
        }
        return;
    }

    const uint index = NodeArgs[3].add(1u);
    if (index >= kMaxCandidateNodes)
        return;

    NodeQueue[index] = uint2(slot, mesh.rootNodeIndex);
    NodeArgs[0].max((index + kNodesPerThreadGroup) / kNodesPerThreadGroup); // 把下一轮 dispatchIndirect 需要的 threadGroupCountX（线程组数）直接算出来写进 NodeArgs[0]
}
