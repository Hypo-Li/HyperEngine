#pragma once
#include "../Common/Binding.slang"

static const uint kNodeThreadGroupSize = 64;
static const uint kNodesPerThreadGroup = 16;
static const uint kMeshletThreadGroupSize = 64;
static const uint kMaxCandidateNodes = 1u << 20;
static const uint kMaxCandidateMeshlets = 1u << 22;
static const uint kMaxVisibleMeshlets = 1u << 22;
static const uint kMaxMaskedVisibleMeshlets = 1u << 20;
static const uint kMaxDoubleSidedVisibleMeshlets = 1u << 20;
static const uint kMaxStreamingRequests = 1u << 12;
static const uint kMeshletDrawVertexCount = 384;
static const uint kInteriorSlotPageRangeKey = 0xFFFFFFFFu;
static const uint kPageRangeFlagHasStreamingPages = 1u << 30;
static const uint kNegativeMinLodErrorBit = 0x80000000u;
static const uint kInvalidChildReference = 0xFFFFFFFFu;
static const uint kInvalidInstanceIndex = 0xFFFFFFFFu;
static const uint kMeshletFlagStreamingLeaf = 0x2u;
static const uint kVisBufferTriangleBits = 7;
static const uint kVGInstanceFlagReceiveDecals = 1u;
static const uint kVGInstanceFlagCastShadow = 1u << 1;

struct VirtualGeometryMeshData
{
    float3 boundsOrigin;
    uint hierarchyOffset;
    float3 boundsExtent;
    uint rootNodeIndex;
    float boundsRadius;
    uint meshIdAndGen;
    uint padding1;
    uint padding2;
};

struct VirtualGeometryInstanceData
{
    uint instanceIndex;
    uint meshIndex;
    uint flags;
    uint doubleSidedMaterialMaskLo;
    uint doubleSidedMaterialMaskHi;
    uint maskedMaterialMaskLo;
    uint maskedMaterialMaskHi;
    uint padding;
};

bool isVirtualGeometryMaterialBitSet(uint lo, uint hi, uint matSlot)
{
    if (matSlot >= 64u)
        return false;
    const uint mask = matSlot < 32u ? lo : hi;
    return (mask & (1u << (matSlot & 31u))) != 0u;
}

bool isVirtualGeometryMaterialDoubleSided(VirtualGeometryInstanceData vgInstance, uint matSlot)
{
    return isVirtualGeometryMaterialBitSet(vgInstance.doubleSidedMaterialMaskLo, vgInstance.doubleSidedMaterialMaskHi, matSlot);
}

bool isVirtualGeometryMaterialMasked(VirtualGeometryInstanceData vgInstance, uint matSlot)
{
    return isVirtualGeometryMaterialBitSet(vgInstance.maskedMaterialMaskLo, vgInstance.maskedMaterialMaskHi, matSlot);
}

struct HierarchyNodeCenterAndErrors
{
    float3 boxBoundsCenter;
    uint errors;
};

struct HierarchyNodeExtentAndChild
{
    float3 boxBoundsExtent;
    uint childReference;
};

struct HierarchyNodePageRangeAndPart
{
    uint pageRangeKey;
    uint meshletCountAndAssembly;
    uint reserved;
};

struct HierarchyNode
{
    float4 lodBounds[4];
    HierarchyNodeCenterAndErrors centerAndErrors[4];
    HierarchyNodeExtentAndChild extentAndChild[4];
    HierarchyNodePageRangeAndPart pageRangeAndPart[4];
};

float decodeFloat16(uint bits)
{
    const uint exponent = (bits >> 10u) & 31u;
    const uint mantissa = bits & 1023u;
    float value;
    if (exponent == 0u)
        value = float(mantissa) * exp2(-24.0);
    else if (exponent == 31u)
        value = asfloat(0x7F800000u | (mantissa << 13u));
    else
        value = asfloat(((exponent + 112u) << 23u) | (mantissa << 13u));
    return (bits & 0x8000u) != 0u ? -value : value;
}

struct ViewSpaceInstance
{
    float4x4 objectToView;
    float minScale;
    float maxScale;
};

ViewSpaceInstance makeViewSpaceInstance(in InstanceData instance)
{
    ViewSpaceInstance result;
    calculateObjectToView(instance.objectToWorld, uViewData.worldToViewRot, uViewData.cameraOrigin, result.objectToView);
    const float3 scale = instanceWorldScale(instance);
    result.minScale = min(scale.x, min(scale.y, scale.z));
    result.maxScale = max(scale.x, max(scale.y, scale.z));
    return result;
}

bool isOrthographicProjection()
{
    return uViewData.viewToClip[3][3] != 0.0;
}

float getNearPlane()
{
    return uViewData.viewToClip[3][2];
}

float getPixelsPerUnit()
{
    return abs(uViewData.viewToClip[1][1]) * uViewData.viewport.w * 0.5;
}

float getProjectedError(float error, float distance, float errorScale)
{
    if (isOrthographicProjection())
        return error * errorScale * getPixelsPerUnit();
    return error * errorScale * getPixelsPerUnit() / max(distance, getNearPlane());
}

bool isSphereVisible(float3 centerVS, float radius, bool depthClampEnable = false)
{
    if (isOrthographicProjection())
    {
        const float2 scaleXY = float2(uViewData.viewToClip[0][0], uViewData.viewToClip[1][1]);
        const float2 clipCenterXY = centerVS.xy * scaleXY + uViewData.viewToClip[3].xy;
        const float2 radiusClipXY = radius * abs(scaleXY);
        if (abs(clipCenterXY.x) > 1.0 + radiusClipXY.x || abs(clipCenterXY.y) > 1.0 + radiusClipXY.y)
            return false;

        const float scaleZ = uViewData.viewToClip[2][2];
        const float clipZ = centerVS.z * scaleZ + uViewData.viewToClip[3][2];
        const float radiusClipZ = radius * abs(scaleZ);
        if (scaleZ < 0.0)
        {
            if (!depthClampEnable && clipZ + radiusClipZ < 0.0)
                return false;
            if (clipZ - radiusClipZ > 1.0)
                return false;
        }
        else
        {
            if (!depthClampEnable && clipZ - radiusClipZ > 1.0)
                return false;
            if (clipZ + radiusClipZ < 0.0)
                return false;
        }
        return true;
    }

    const float distance = -centerVS.z;
    if (!depthClampEnable && distance + radius < getNearPlane())
        return false;

    const float tanHalfFovX = 1.0 / uViewData.viewToClip[0][0];
    const float tanHalfFovY = 1.0 / uViewData.viewToClip[1][1];

    const float3 nRight = normalize(cross(float3(0, 1, 0), float3(tanHalfFovX, 0, -1)));
    if (dot(nRight, centerVS) < -radius)
        return false;

    const float3 nLeft = normalize(cross(float3(-tanHalfFovX, 0, -1), float3(0, 1, 0)));
    if (dot(nLeft, centerVS) < -radius)
        return false;

    const float3 nTop = normalize(cross(float3(0, tanHalfFovY, -1), float3(1, 0, 0)));
    if (dot(nTop, centerVS) < -radius)
        return false;

    const float3 nBottom = normalize(cross(float3(1, 0, 0), float3(0, -tanHalfFovY, -1)));
    if (dot(nBottom, centerVS) < -radius)
        return false;

    return true;
}

static const uint kOcclusionFlagFirstPass = 1u << 0;
static const uint kOcclusionFlagEnabled = 1u << 1;
static const uint kOcclusionFlagDepthClamp = 1u << 2;
static const uint kOcclusionFlagSoftwareRaster = 1u << 3;
static const uint kOcclusionFlagMeshShader = 1u << 4;
static const float kSoftwareRasterMaxPixels = 32.0;

struct OcclusionViewData
{
    float4x4 worldToViewRot;
    float4x4 viewToClip;
    float3 cameraOrigin;
    float padding;
};

struct OcclusionParams
{
    OcclusionViewData previousView;
    OcclusionViewData currentView;
    float2 hzbUvFactor;
    uint2 hzbBaseExtent;
    uint hzbMipCount;
    uint flags;
    uint requiredInstanceFlags;
};

bool isSphereOccludedByHZB(float3 centerVS, float radius, float4x4 viewToClip,
                           Texture2D<float2> hzb, OcclusionParams params)
{
    if ((params.flags & kOcclusionFlagEnabled) == 0u || params.hzbMipCount == 0u
        || any(params.hzbBaseExtent == uint2(0u)))
        return false;
    const float cx = centerVS.x;
    const float cy = centerVS.y;
    const float cz = -centerVS.z;
    const float nearPlane = viewToClip[3][2];
    if (cz <= radius + nearPlane)
        return false;
    const float czr2 = cz * cz - radius * radius;
    const float vx = sqrt(cx * cx + czr2);
    const float vy = sqrt(cy * cy + czr2);
    const float minX = (vx * cx - cz * radius) / (vx * cz + cx * radius) * viewToClip[0][0];
    const float maxX = (vx * cx + cz * radius) / (vx * cz - cx * radius) * viewToClip[0][0];
    const float minY = (vy * cy - cz * radius) / (vy * cz + cy * radius) * viewToClip[1][1];
    const float maxY = (vy * cy + cz * radius) / (vy * cz - cy * radius) * viewToClip[1][1];
    const float2 uvMin = clamp(float2(minX * 0.5 + 0.5, maxY * -0.5 + 0.5) * params.hzbUvFactor, float2(0.0), params.hzbUvFactor);
    const float2 uvMax = clamp(float2(maxX * 0.5 + 0.5, minY * -0.5 + 0.5) * params.hzbUvFactor, float2(0.0), params.hzbUvFactor);
    const float2 size = (uvMax - uvMin) * float2(params.hzbBaseExtent);
    const uint mip = min(uint(max(ceil(log2(max(max(size.x, size.y), 1e-6))), 0.0)), params.hzbMipCount - 1u);
    if (max(size.x, size.y) > exp2(float(mip)))
        return false;
    const int2 extent = int2(max(params.hzbBaseExtent >> mip, uint2(1u)));
    const int2 lo = clamp(int2(uvMin * float2(extent)), int2(0), extent - 1);
    const int2 hi = clamp(int2(uvMax * float2(extent)), int2(0), extent - 1);
    const float furthest = min(min(hzb.Load(int3(lo.x, lo.y, mip)).r, hzb.Load(int3(hi.x, lo.y, mip)).r),
                               min(hzb.Load(int3(lo.x, hi.y, mip)).r, hzb.Load(int3(hi.x, hi.y, mip)).r));
    return nearPlane / (cz - radius) < furthest;
}

bool isInstanceBoundsOccluded(InstanceData instance, float3 center, float radius,
                              Texture2D<float2> hzb, OcclusionParams params)
{
    const bool firstPass = (params.flags & kOcclusionFlagFirstPass) != 0u;
    WorldMatrix transform = firstPass ? instance.prevObjectToWorld : instance.objectToWorld;
    float4x4 objectToView;
    if (firstPass)
        calculateObjectToView(transform, uViewData.prevWorldToViewRot, uViewData.prevCameraOrigin, objectToView);
    else
        calculateObjectToView(transform, uViewData.worldToViewRot, uViewData.cameraOrigin, objectToView);
    const float3x3 rs = float3x3(transform.RSOffset);
    // Frobenius norm bounds the largest singular value, including shear.
    const float scale = sqrt(dot(rs[0], rs[0]) + dot(rs[1], rs[1]) + dot(rs[2], rs[2]));
    const float3 centerVS = mul(float4(center, 1.0), objectToView).xyz;
    const float4x4 projection = firstPass ? params.previousView.viewToClip : params.currentView.viewToClip;
    return isSphereOccludedByHZB(centerVS, radius * scale, projection, hzb, params);
}
