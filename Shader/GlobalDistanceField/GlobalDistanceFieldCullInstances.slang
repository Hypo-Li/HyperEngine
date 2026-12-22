#include "GlobalDistanceFieldObject.slang"

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<uint> GdfState;

[[vk::binding(1, 2)]]
StructuredBuffer<uint> MeshShapeData;

[[vk::binding(2, 2)]]
StructuredBuffer<MeshInstanceData> MeshInstanceDataBuffer;

[[vk::binding(3, 2)]]
RWStructuredBuffer<Atomic<uint>> Control;

[[vk::binding(4, 2)]]
RWStructuredBuffer<uint> ObjectList;

struct GlobalDistanceFieldCullInstancesPushConstants
{
    uint isDynamicLayer;
    uint instanceCapacity;
    uint instanceCount;
};
[[vk::push_constant]]
GlobalDistanceFieldCullInstancesPushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint meshInstanceIndex = dispatchThreadId.x;
    if (meshInstanceIndex >= PC.instanceCount)
        return;

    MeshInstanceData meshInstance = MeshInstanceDataBuffer[meshInstanceIndex];
    if ((meshInstance.flags & kMeshInstanceFlagGlobalDistanceFieldCandidate) == 0u)
        return;

    bool isDynamic = (meshInstance.flags & kMeshInstanceFlagGlobalDistanceFieldDynamic) != 0u;
    if (isDynamic != (PC.isDynamicLayer != 0u))
        return;

    InstanceData instance = sInstanceData[meshInstance.instanceIndex];
    if ((instance.flags & InstanceFlags::Visible) == InstanceFlags::None)
        return;

    SparseDistanceFieldObject obj = loadSparseDistanceFieldObject(MeshShapeData, meshInstance.meshShapeDataOffset, 0);

    for (uint cascadeIndex = 0; cascadeIndex < uint(kGlobalDistanceFieldCascadeCount); ++cascadeIndex)
    {
        GlobalDistanceFieldCascadeInfo cascade = globalDistanceFieldCascadeInfoAtIndex(GdfState, cascadeIndex);
        GlobalDistanceFieldObjectBounds bounds = globalDistanceFieldObjectBounds(instance, obj, cascade.center);

        float influence = globalDistanceFieldInfluenceRange(cascade);
        float distanceSquared = globalDistanceFieldAabbDistanceSquared(
            float3(0.0), float3(cascade.halfExtent), bounds.center, bounds.extent);
        if (distanceSquared < influence * influence)
        {
            uint destIndex = Control[kGlobalDistanceFieldControlObjectCounts + cascadeIndex].add(1u);
            ObjectList[cascadeIndex * PC.instanceCapacity + destIndex] = meshInstanceIndex;
        }
    }
}
