#include "Common.slang"

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<HierarchyNode> HierarchyNodes;

[[vk::binding(1, 2)]]
StructuredBuffer<VirtualGeometryInstanceData> VGInstances;

[[vk::binding(2, 2)]]
StructuredBuffer<VirtualGeometryMeshData> VGMeshes;

[[vk::binding(3, 2)]]
StructuredBuffer<uint2> NodeQueueIn;

[[vk::binding(4, 2)]]
RWStructuredBuffer<uint2> NodeQueueOut;

[[vk::binding(5, 2)]]
StructuredBuffer<uint> NodeArgsIn;

[[vk::binding(6, 2)]]
RWStructuredBuffer<Atomic<uint>> NodeArgsOut;

[[vk::binding(7, 2)]]
RWStructuredBuffer<uint2> CandidateMeshlets;

[[vk::binding(8, 2)]]
RWStructuredBuffer<Atomic<uint>> CandidateMeshletArgs;

[[vk::binding(9, 2)]] Texture2D<float2> HZB;
[[vk::binding(10, 2)]] ConstantBuffer<OcclusionParams> Occlusion;
[[vk::binding(11, 2)]] RWStructuredBuffer<uint3> OccludedNodes;
[[vk::binding(12, 2)]] RWStructuredBuffer<Atomic<uint>> OccludedNodeArgs;
[[vk::binding(13, 2)]] RWStructuredBuffer<Atomic<uint>> StreamingRequests;

struct PushConstants
{
    uint level;
    float maxPixelError;
    uint postSeed;
};
[[vk::push_constant]]
PushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const bool firstPass = (Occlusion.flags & kOcclusionFlagFirstPass) != 0u;
    const bool postSeed = !firstPass && PC.postSeed != 0u;
    const uint nodeCount = postSeed ? min(OccludedNodeArgs[3].load(), kMaxCandidateNodes)
                                    : min(NodeArgsIn[PC.level * 4u + 3u], kMaxCandidateNodes);
    const uint entryIndex = postSeed ? dispatchThreadId.x : dispatchThreadId.x >> 2u;
    const uint slot = postSeed ? (entryIndex < nodeCount ? OccludedNodes[entryIndex].z : 0u) : dispatchThreadId.x & 3u;
    if (entryIndex >= nodeCount)
        return;

    const uint2 entry = postSeed ? OccludedNodes[entryIndex].xy : NodeQueueIn[entryIndex];
    const VirtualGeometryInstanceData vgInstance = VGInstances[entry.x];
    const VirtualGeometryMeshData mesh = VGMeshes[vgInstance.meshIndex];
    const uint nodeIndex = mesh.hierarchyOffset + entry.y;

    const uint pageRangeKey = HierarchyNodes[nodeIndex].pageRangeAndPart[slot].pageRangeKey;
    if (pageRangeKey == 0u)
        return;

    const InstanceData instance = sInstanceData[vgInstance.instanceIndex];
    const ViewSpaceInstance viewSpaceInstance = makeViewSpaceInstance(instance);

    const bool depthClamp = (Occlusion.flags & kOcclusionFlagDepthClamp) != 0u;
    const float3 boxCenter = HierarchyNodes[nodeIndex].centerAndErrors[slot].boxBoundsCenter;
    const float3 boxExtent = HierarchyNodes[nodeIndex].extentAndChild[slot].boxBoundsExtent;
    const float3 boxCenterVS = mul(float4(boxCenter, 1.0), viewSpaceInstance.objectToView).xyz;
    if (!isSphereVisible(boxCenterVS, length(boxExtent) * viewSpaceInstance.maxScale, depthClamp))
        return;

    if (isInstanceBoundsOccluded(instance, boxCenter, length(boxExtent), HZB, Occlusion))
    {
        if (firstPass)
        {
            const uint pending = OccludedNodeArgs[3].add(1u);
            if (pending < kMaxCandidateNodes)
            {
                OccludedNodes[pending] = uint3(entry, slot);
                OccludedNodeArgs[0].max((pending + 64u) / 64u);
            }
        }
        return;
    }

    const float4 lodBounds = HierarchyNodes[nodeIndex].lodBounds[slot];
    const float3 lodCenterVS = mul(float4(lodBounds.xyz, 1.0), viewSpaceInstance.objectToView).xyz;
    const float lodRadius = lodBounds.w * viewSpaceInstance.maxScale;
    const float lodDistance = -lodCenterVS.z;

    const uint errors = HierarchyNodes[nodeIndex].centerAndErrors[slot].errors;
    const float maxParentError = decodeFloat16(errors & 0xFFFFu);
    const float projectedParentError = getProjectedError(maxParentError, lodDistance - lodRadius, viewSpaceInstance.maxScale);
    if (projectedParentError <= PC.maxPixelError)
        return;

    if (pageRangeKey == kInteriorSlotPageRangeKey)
    {
        const uint childNode = HierarchyNodes[nodeIndex].extentAndChild[slot].childReference;
        const uint outBase = (PC.level + 1u) * 4u;
        const uint index = NodeArgsOut[outBase + 3u].add(1u);
        if (index < kMaxCandidateNodes)
        {
            NodeQueueOut[index] = uint2(entry.x, childNode);
            NodeArgsOut[outBase].max((index + kNodesPerThreadGroup) / kNodesPerThreadGroup);
        }
        return;
    }

    const bool minErrorIsUnresolved = (errors & kNegativeMinLodErrorBit) != 0u;
    const float minError = decodeFloat16((errors >> 16u) & 0x7FFFu);
    if (!minErrorIsUnresolved
        && getProjectedError(minError, lodDistance + lodRadius, viewSpaceInstance.maxScale) > PC.maxPixelError)
        return;

    if ((pageRangeKey & kPageRangeFlagHasStreamingPages) != 0u)
    {
        const uint reqIndex = StreamingRequests[0u].add(1u);
        if (reqIndex < kMaxStreamingRequests)
        {
            const float priority = max(projectedParentError / max(PC.maxPixelError, 1e-4), 1e-4);
            const uint baseOffset = 1u + reqIndex * 3u;
            StreamingRequests[baseOffset + 0u].store(mesh.meshIdAndGen);
            StreamingRequests[baseOffset + 1u].store(pageRangeKey);
            StreamingRequests[baseOffset + 2u].store(asuint(priority));
        }
    }

    const uint meshletCount = HierarchyNodes[nodeIndex].pageRangeAndPart[slot].meshletCountAndAssembly >> 16u;
    const uint childReference = HierarchyNodes[nodeIndex].extentAndChild[slot].childReference;
    if (meshletCount == 0u || childReference == kInvalidChildReference)
        return;

    const uint baseIndex = CandidateMeshletArgs[3].add(meshletCount);
    for (uint i = 0u; i < meshletCount; ++i)
    {
        const uint index = baseIndex + i;
        if (index >= kMaxCandidateMeshlets)
            break;
        CandidateMeshlets[index] = uint2(entry.x, childReference + i);
    }
    CandidateMeshletArgs[0].max((baseIndex + meshletCount + kMeshletThreadGroupSize - 1u) / kMeshletThreadGroupSize);
}
