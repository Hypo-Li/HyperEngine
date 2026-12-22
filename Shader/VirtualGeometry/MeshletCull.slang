#include "MeshletAccess.slang"

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

[[vk::binding(0, 2)]]
StructuredBuffer<VirtualGeometryInstanceData> VGInstances;

[[vk::binding(1, 2)]]
StructuredBuffer<uint2> CandidateMeshlets;

[[vk::binding(2, 2)]]
StructuredBuffer<uint> CandidateMeshletArgs;

[[vk::binding(3, 2)]]
RWStructuredBuffer<uint2> VisibleMeshlets;

[[vk::binding(4, 2)]]
RWStructuredBuffer<Atomic<uint>> DrawArgs;

[[vk::binding(5, 2)]] Texture2D<float2> HZB;
[[vk::binding(6, 2)]] ConstantBuffer<OcclusionParams> Occlusion;
[[vk::binding(7, 2)]] RWStructuredBuffer<uint2> OccludedMeshlets;
[[vk::binding(10, 2)]] RWStructuredBuffer<Atomic<uint>> OccludedMeshletArgs;
[[vk::binding(11, 2)]] RWStructuredBuffer<Atomic<uint>> SWDrawArgs;
[[vk::binding(12, 2)]] RWStructuredBuffer<Atomic<uint>> MaskedArgs;

struct PushConstants
{
    float maxPixelError;
    uint postOccluded;
};
[[vk::push_constant]]
PushConstants PC;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const bool firstPass = (Occlusion.flags & kOcclusionFlagFirstPass) != 0u;
    const bool postOccluded = !firstPass && PC.postOccluded != 0u;
    const uint candidateCount = postOccluded ? min(OccludedMeshletArgs[3].load(), kMaxCandidateMeshlets)
                                              : min(CandidateMeshletArgs[3], kMaxCandidateMeshlets);

    bool hw = false;
    bool hwDoubleSided = false;
    bool sw = false;
    bool masked = false;
    uint2 candidate = uint2(0u, 0u);

    if (dispatchThreadId.x < candidateCount)
    {
        candidate = postOccluded ? OccludedMeshlets[dispatchThreadId.x] : CandidateMeshlets[dispatchThreadId.x];
        const uint pageId = candidate.y >> 8u;
        const uint meshletIndex = candidate.y & 255u;
        const uint pageBase = getPageBase(pageId);
        const uint meshletCount = getPageMeshletCount(pageBase);
        if (meshletIndex < meshletCount)
        {
            const VirtualGeometryInstanceData vgInstance = VGInstances[candidate.x];
            const InstanceData instance = sInstanceData[vgInstance.instanceIndex];
            const ViewSpaceInstance viewSpaceInstance = makeViewSpaceInstance(instance);

            const uint4 row2 = loadMeshletRow(pageBase, meshletCount, 2u, meshletIndex);
            const uint4 row3 = loadMeshletRow(pageBase, meshletCount, 3u, meshletIndex);
            const uint4 row4 = loadMeshletRow(pageBase, meshletCount, 4u, meshletIndex);

            const float4 lodBounds = asfloat(row2);
            const float3 lodCenterVS = mul(float4(lodBounds.xyz, 1.0), viewSpaceInstance.objectToView).xyz;
            const float lodDistance = -lodCenterVS.z - lodBounds.w * viewSpaceInstance.maxScale;
            const float lodError = decodeFloat16(row3.w & 0xFFFFu);
            const bool streamingLeaf = (row4.w & kMeshletFlagStreamingLeaf) != 0u;
            bool visible = (getProjectedError(lodError, lodDistance, viewSpaceInstance.maxScale) <= PC.maxPixelError) || streamingLeaf;

            const bool depthClamp = (Occlusion.flags & kOcclusionFlagDepthClamp) != 0u;
            const float3 boxCenter = asfloat(row3.xyz);
            const float3 boxExtent = asfloat(row4.xyz);
            const float3 boxCenterVS = mul(float4(boxCenter, 1.0), viewSpaceInstance.objectToView).xyz;
            const float boxRadius = length(boxExtent) * viewSpaceInstance.maxScale;
            if (visible && !isSphereVisible(boxCenterVS, boxRadius, depthClamp))
                visible = false;

            if (visible && vgInstance.doubleSidedMaterialMaskLo == 0u && vgInstance.doubleSidedMaterialMaskHi == 0u)
            {
                const uint normalCone = loadMeshletRow(pageBase, meshletCount, 6u, meshletIndex).x;
                if (normalCone != 0u)
                {
                    const float3 coneAxisOS = float3(
                        float(int(normalCone << 24u) >> 24),
                        float(int(normalCone << 16u) >> 24),
                        float(int(normalCone << 8u) >> 24)
                    );
                    const float coneCutoff = float(normalCone >> 24u) / 255.0;
                    const float3 coneAxisVS = mul(mul(coneAxisOS, instance.objectToWorldNormalRot), uViewData.worldToViewRot);
                    const float axisLen = length(coneAxisVS);
                    if (axisLen > 1e-6)
                    {
                        const float3 axisVS = coneAxisVS / axisLen;
                        if (isOrthographicProjection())
                        {
                            if (-axisVS.z >= coneCutoff)
                                visible = false;
                        }
                        else if (dot(boxCenterVS, axisVS) >= coneCutoff * length(boxCenterVS) + boxRadius)
                        {
                            visible = false;
                        }
                    }
                }
            }

            if (visible && isInstanceBoundsOccluded(instance, boxCenter, length(boxExtent), HZB, Occlusion))
            {
                if (firstPass)
                {
                    const uint pending = OccludedMeshletArgs[3].add(1u);
                    if (pending < kMaxCandidateMeshlets)
                    {
                        OccludedMeshlets[pending] = candidate;
                        OccludedMeshletArgs[0].max((pending + 64u) / 64u);
                    }
                }
                visible = false;
            }

            if (visible)
            {
                const bool swEnabled = (Occlusion.flags & kOcclusionFlagSoftwareRaster) != 0u;
                const bool ortho = isOrthographicProjection();
                const float2 vp = uViewData.viewport.zw;
                bool hasScreenRect = false;
                float2 pxMin = float2(0.0, 0.0);
                float2 pxMax = float2(0.0, 0.0);

                if (ortho)
                {
                    const float2 scaleXY = float2(uViewData.viewToClip[0][0], uViewData.viewToClip[1][1]);
                    const float2 clipCenterXY = boxCenterVS.xy * scaleXY + uViewData.viewToClip[3].xy;
                    const float2 radiusClipXY = boxRadius * abs(scaleXY);
                    const float2 ndcMin = clipCenterXY - radiusClipXY;
                    const float2 ndcMax = clipCenterXY + radiusClipXY;
                    pxMin = float2(ndcMin.x * 0.5 + 0.5, ndcMax.y * -0.5 + 0.5) * vp;
                    pxMax = float2(ndcMax.x * 0.5 + 0.5, ndcMin.y * -0.5 + 0.5) * vp;
                    hasScreenRect = true;
                }
                else
                {
                    const float cz = -boxCenterVS.z;
                    const float nearPlane = getNearPlane();
                    if (cz > boxRadius + nearPlane)
                    {
                        const float czr2 = cz * cz - boxRadius * boxRadius;
                        const float vx = sqrt(boxCenterVS.x * boxCenterVS.x + czr2);
                        const float vy = sqrt(boxCenterVS.y * boxCenterVS.y + czr2);
                        const float minX = (vx * boxCenterVS.x - cz * boxRadius) / (vx * cz + boxCenterVS.x * boxRadius) * uViewData.viewToClip[0][0];
                        const float maxX = (vx * boxCenterVS.x + cz * boxRadius) / (vx * cz - boxCenterVS.x * boxRadius) * uViewData.viewToClip[0][0];
                        const float minY = (vy * boxCenterVS.y - cz * boxRadius) / (vy * cz + boxCenterVS.y * boxRadius) * uViewData.viewToClip[1][1];
                        const float maxY = (vy * boxCenterVS.y + cz * boxRadius) / (vy * cz - boxCenterVS.y * boxRadius) * uViewData.viewToClip[1][1];
                        pxMin = float2(minX * 0.5 + 0.5, maxY * -0.5 + 0.5) * vp;
                        pxMax = float2(maxX * 0.5 + 0.5, minY * -0.5 + 0.5) * vp;
                        hasScreenRect = true;
                    }
                    else
                    {
                        hw = true;
                    }
                }

                bool classifyVisible = false;
                bool forceHardware = false;
                if (hasScreenRect)
                {
                    const int2 pMin = max(int2(ceil(pxMin - 0.5)), int2(0));
                    const int2 pMax = min(int2(floor(pxMax - 0.5)), int2(vp) - 1);
                    classifyVisible = all(pMax >= pMin);
                }
                else
                {
                    classifyVisible = hw;
                    forceHardware = hw;
                    hw = false;
                }

                if (classifyVisible)
                {
                    bool hasOpaque = false;
                    bool hasOpaqueDoubleSided = false;
                    bool hasMasked = false;
                    const bool anyMasked = (vgInstance.maskedMaterialMaskLo | vgInstance.maskedMaterialMaskHi) != 0u;
                    const bool anyDoubleSided = (vgInstance.doubleSidedMaterialMaskLo | vgInstance.doubleSidedMaterialMaskHi) != 0u;
                    if (anyMasked || anyDoubleSided)
                    {
                        const uint4 row0 = loadMeshletRow(pageBase, meshletCount, 0u, meshletIndex);
                        const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshletIndex);
                        const uint triangleCount = row0.y & 255u;
                        const uint info = row5.w;
                        if ((info & 0xFE000000u) != 0xFE000000u)
                        {
                            const uint length0 = ((info >> 18u) & 127u) + 1u;
                            const uint length1 = (info >> 25u) & 127u;
                            const uint slot0 = info & 63u;
                            if (anyMasked && isVirtualGeometryMaterialMasked(vgInstance, slot0))
                                hasMasked = true;
                            else
                            {
                                hasOpaque = true;
                                if (anyDoubleSided && isVirtualGeometryMaterialDoubleSided(vgInstance, slot0))
                                    hasOpaqueDoubleSided = true;
                            }
                            if (length1 > 0u)
                            {
                                const uint slot1 = (info >> 6u) & 63u;
                                if (anyMasked && isVirtualGeometryMaterialMasked(vgInstance, slot1))
                                    hasMasked = true;
                                else
                                {
                                    hasOpaque = true;
                                    if (anyDoubleSided && isVirtualGeometryMaterialDoubleSided(vgInstance, slot1))
                                        hasOpaqueDoubleSided = true;
                                }
                            }
                            if (triangleCount > length0 + length1)
                            {
                                const uint slot2 = (info >> 12u) & 63u;
                                if (anyMasked && isVirtualGeometryMaterialMasked(vgInstance, slot2))
                                    hasMasked = true;
                                else
                                {
                                    hasOpaque = true;
                                    if (anyDoubleSided && isVirtualGeometryMaterialDoubleSided(vgInstance, slot2))
                                        hasOpaqueDoubleSided = true;
                                }
                            }
                        }
                        else
                        {
                            const uint offset = info & 0x7FFFFu;
                            const uint count = ((info >> 19u) & 63u) + 1u;
                            for (uint r = 0u; r < count; ++r)
                            {
                                const uint slot = (PagePool[pageBase + offset + r] >> 16u) & 63u;
                                if (anyMasked && isVirtualGeometryMaterialMasked(vgInstance, slot))
                                    hasMasked = true;
                                else
                                {
                                    hasOpaque = true;
                                    if (anyDoubleSided && isVirtualGeometryMaterialDoubleSided(vgInstance, slot))
                                        hasOpaqueDoubleSided = true;
                                }
                            }
                        }
                    }
                    else
                    {
                        hasOpaque = true;
                    }

                    masked = hasMasked;
                    if (hasOpaque)
                    {
                        if (forceHardware)
                        {
                            if (hasOpaqueDoubleSided)
                                hwDoubleSided = true;
                            else
                                hw = true;
                        }
                        else
                        {
                            const float2 pxSize = pxMax - pxMin;
                            if (swEnabled && max(pxSize.x, pxSize.y) <= kSoftwareRasterMaxPixels)
                                sw = true;
                            else if (hasOpaqueDoubleSided)
                                hwDoubleSided = true;
                            else
                                hw = true;
                        }
                    }
                }
            }
        }
    }

    const bool useMeshShader = (Occlusion.flags & kOcclusionFlagMeshShader) != 0u;
    const uint hwCount = WaveActiveSum(hw ? 1u : 0u);
    const uint hwOffset = WavePrefixSum(hw ? 1u : 0u);
    uint hwBase = 0u;
    if (WaveIsFirstLane() && hwCount > 0u)
        hwBase = useMeshShader ? DrawArgs[0].add(hwCount) : DrawArgs[1].add(hwCount);
    hwBase = WaveReadLaneFirst(hwBase);
    if (hw)
    {
        const uint mainVisibleCount = min(DrawArgs[4].load(), kMaxVisibleMeshlets);
        const uint localIndex = hwBase + hwOffset;
        if (localIndex < kMaxVisibleMeshlets - mainVisibleCount)
            VisibleMeshlets[mainVisibleCount + localIndex] = candidate;
    }

    const uint hwDoubleSidedCount = WaveActiveSum(hwDoubleSided ? 1u : 0u);
    const uint hwDoubleSidedOffset = WavePrefixSum(hwDoubleSided ? 1u : 0u);
    uint hwDoubleSidedBase = 0u;
    if (WaveIsFirstLane() && hwDoubleSidedCount > 0u)
        hwDoubleSidedBase = useMeshShader ? DrawArgs[5].add(hwDoubleSidedCount) : DrawArgs[6].add(hwDoubleSidedCount);
    hwDoubleSidedBase = WaveReadLaneFirst(hwDoubleSidedBase);
    if (hwDoubleSided)
    {
        const uint mainDoubleSidedCount = min(DrawArgs[9].load(), kMaxDoubleSidedVisibleMeshlets);
        const uint localIndex = hwDoubleSidedBase + hwDoubleSidedOffset;
        if (localIndex < kMaxDoubleSidedVisibleMeshlets - mainDoubleSidedCount)
            VisibleMeshlets[kMaxVisibleMeshlets + kMaxMaskedVisibleMeshlets + mainDoubleSidedCount + localIndex] = candidate;
    }

    const uint swCount = WaveActiveSum(sw ? 1u : 0u);
    const uint swOffset = WavePrefixSum(sw ? 1u : 0u);
    uint swBase = 0u;
    if (WaveIsFirstLane() && swCount > 0u)
    {
        swBase = SWDrawArgs[3].add(swCount);
        SWDrawArgs[0].max(min(swBase + swCount, kMaxVisibleMeshlets));
    }
    swBase = WaveReadLaneFirst(swBase);
    if (sw)
    {
        const uint mainSwCount = min(SWDrawArgs[4].load(), kMaxVisibleMeshlets);
        const uint localIndex = swBase + swOffset;
        if (localIndex < kMaxVisibleMeshlets - mainSwCount)
            VisibleMeshlets[kMaxVisibleMeshlets - 1u - (mainSwCount + localIndex)] = candidate;
    }

    const uint maskedCount = WaveActiveSum(masked ? 1u : 0u);
    const uint maskedOffset = WavePrefixSum(masked ? 1u : 0u);
    uint maskedBase = 0u;
    if (WaveIsFirstLane() && maskedCount > 0u)
        maskedBase = MaskedArgs[0].add(maskedCount);
    maskedBase = WaveReadLaneFirst(maskedBase);
    if (masked)
    {
        const uint mainMaskedCount = min(MaskedArgs[1].load(), kMaxMaskedVisibleMeshlets);
        const uint localIndex = maskedBase + maskedOffset;
        if (localIndex < kMaxMaskedVisibleMeshlets - mainMaskedCount)
            VisibleMeshlets[kMaxVisibleMeshlets + mainMaskedCount + localIndex] = candidate;
    }
}
