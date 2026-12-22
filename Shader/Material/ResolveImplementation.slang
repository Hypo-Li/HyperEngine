#if RHI_BACKEND == RHI_BACKEND_WEBGPU
#undef Texture2D
#undef Texture2DArray
#undef Texture3D
#undef TextureCube
#endif

#ifndef RESOLVE_GRAD
#define RESOLVE_GRAD 0
#endif

#if RESOLVE_GRAD
#define RESOLVE_VALUE(x) (x).value
typedef GradFloat3 ResolveLambda;
#else
#define RESOLVE_VALUE(x) (x)
typedef float3 ResolveLambda;
#endif

#include <Common/GBufferEncoding.slang>

#if RESOLVE_VG
#define MESHLET_ACCESS_SET 3
#define MESHLET_ACCESS_PAGEPOOL_BINDING PASS_BINDING(6)
#define MESHLET_ACCESS_PAGETABLE_BINDING PASS_BINDING(7)
#include <VirtualGeometry/MeshletAccess.slang>
[[vk::binding(PASS_BINDING(0), 3)]] Texture2D<uint> VGVBuffer;
[[vk::binding(PASS_BINDING(1), 3)]] StructuredBuffer<VirtualGeometryInstanceData> VGInstances;
[[vk::binding(PASS_BINDING(2), 3)]] StructuredBuffer<uint2> VGVisibleMeshlets;
[[vk::binding(PASS_BINDING(3), 3)]] StructuredBuffer<uint> VGBinCounts;
[[vk::binding(PASS_BINDING(4), 3)]] StructuredBuffer<uint> VGBinOffsets;
[[vk::binding(PASS_BINDING(5), 3)]] StructuredBuffer<uint2> VGBinItems;
[[vk::binding(PASS_BINDING(15), 3)]] StructuredBuffer<uint2> VGInstanceMaterialOffsets;
[[vk::binding(PASS_BINDING(16), 3)]] StructuredBuffer<uint> VGMaterialBins;
#else
[[vk::binding(PASS_BINDING(1), 3)]]
StructuredBuffer<uint> sGeometry;

[[vk::binding(PASS_BINDING(2), 3)]]
Texture2D<uint2> sVisBuffer;
#endif

#if RESOLVE_VG
#define RESOLVE_OUTPUT_BINDING(i) PASS_BINDING((i) + 8)
#else
#define RESOLVE_OUTPUT_BINDING(i) PASS_BINDING((i) + 3)
#endif
[[vk::binding(RESOLVE_OUTPUT_BINDING(0), 3)]]
[format("rgba16f")]
WTexture2D<float4> sSceneColor;

[[vk::binding(RESOLVE_OUTPUT_BINDING(1), 3)]]
[format("rgb10_a2")]
WTexture2D<float4> sGBufferA;

[[vk::binding(RESOLVE_OUTPUT_BINDING(2), 3)]]
[format("rgba8")]
WTexture2D<float4> sGBufferB;

[[vk::binding(RESOLVE_OUTPUT_BINDING(3), 3)]]
[format("rgba8")]
WTexture2D<float4> sGBufferC;

[[vk::binding(RESOLVE_OUTPUT_BINDING(4), 3)]]
[format("rgba8")]
WTexture2D<float4> sGBufferD;

[[vk::binding(RESOLVE_OUTPUT_BINDING(5), 3)]]
[format("r32ui")]
WTexture2D<uint> sGBufferE;

[[vk::binding(RESOLVE_OUTPUT_BINDING(6), 3)]]
[format("rgba16")]
WTexture2D<float4> sVelocity;

#if RESOLVE_VG
struct ResolveParams { uint binIndex; };
[[vk::push_constant]] ResolveParams PC;
#else
// 跟 ResolvePass.cpp 里的 ResolveParams 逐字段一致
struct ResolveParams
{
    uint materialAndSection; // materialId [0,20) | sectionIndex [20,28) | 32 位索引 [28]
    uint geometryAndMask;    // geometryId [0,20) | attributeMask [20,30)
    uint firstIndexAddress;  // 本 section 第一个索引在 sGeometry 里的字节地址
    int vertexOffset;
    uint positionOffset;
    uint normalOffset;
    uint tangentOffset;
    uint colorOffset;
    uint4 texCoordOffsets;
    uint4 extraStreamOffsets; // 含义由顶点布局定; Skeletal: {Bone_Weight0 骨骼索引, 权重, Bone_Weight1 骨骼索引, 权重}
};
[[vk::push_constant]]
ResolveParams PC;

uint pcMaterialId()
{
    return PC.materialAndSection & 0xFFFFFu;
}

uint pcSectionIndex()
{
    return (PC.materialAndSection >> 20) & 0xFFu;
}

uint pcGeometryId()
{
    return PC.geometryAndMask & 0xFFFFFu;
}

uint pcAttributeMask()
{
    return PC.geometryAndMask >> 20;
}
#endif

// 位值跟 hyp::VertexAttributeMask 一致
static const uint kHasNormal = 1u << 1;
static const uint kHasTangent = 1u << 2;
static const uint kHasColor = 1u << 3;
static const uint kHasTexCoord0 = 1u << 4;
static const uint kHasBoneWeight0 = 1u << 8;

#if RESOLVE_VG
uint pcAttributeMask() { return kHasColor; }
bool hasTexCoordStream(uint channel) { return true; }

struct GeometryPuller : IVertexSource
{
    uint pageBase;
    uint4 row0;
    uint4 row1;
    uint4 row5;
    MeshInstanceData meshInstance;
    uint subInstance;
    MeshInstanceData loadMeshInstance() { return meshInstance; }
    uint loadSubInstanceIndex() { return subInstance; }
    float3 loadPosition(uint vertex) { return decodeVertexPosition(pageBase, row0, row1, vertex); }
    float3 loadNormal(uint vertex) { return decodeVertexNormal(pageBase, row1, row5, vertex); }
    float4 loadTangent(uint vertex) { return decodeVertexTangent(pageBase, row1, row5, vertex); }
    float4 loadColor(uint vertex) { return decodeVertexColor(pageBase, row0, row1, row5, vertex); }
    float2 loadTexCoord(uint channel, uint vertex) { return decodeVertexTexCoord(pageBase, row0, row1, row5, vertex, channel); }
    bool hasBoneGroup(uint group) { return false; }
    uint4 loadBoneIndices(uint group, uint vertex) { return uint4(0); }
    float4 loadBoneWeights(uint group, uint vertex) { return float4(0); }
};

bool vgBelongs(uint vis)
{
    if (vis == 0u) return false;
    const uint2 visible = VGVisibleMeshlets[(vis >> kVisBufferTriangleBits) - 1u];
    const uint pageBase = getPageBase(visible.y >> 8u);
    const uint4 row5 = loadMeshletRow(pageBase, getPageMeshletCount(pageBase), 5u, visible.y & 255u);
    const uint slot = getTriangleMaterialSlot(pageBase, row5, vis & ((1u << kVisBufferTriangleBits) - 1u));
    const uint2 matRange = VGInstanceMaterialOffsets[visible.x];
    if (slot >= matRange.y) return false;
    return VGMaterialBins[matRange.x + slot] == PC.binIndex;
}
#else
// sectionSlot 是索引在本 section 内的下标
uint loadVertexIndex(uint sectionSlot)
{
    uint raw;
    if ((PC.materialAndSection & (1u << 28)) != 0u)
    {
        raw = sGeometry[(PC.firstIndexAddress >> 2) + sectionSlot];
    }
    else
    {
        const uint byteAddress = PC.firstIndexAddress + sectionSlot * 2u;
        const uint word = sGeometry[byteAddress >> 2];
        raw = (byteAddress & 2u) != 0u ? (word >> 16) : (word & 0xFFFFu);
    }
    return uint(int(raw) + PC.vertexOffset);
}

float3 loadFloat3(uint streamOffset, uint vertex)
{
    const uint word = (streamOffset >> 2) + vertex * 3u;
    return asfloat(uint3(sGeometry[word], sGeometry[word + 1u], sGeometry[word + 2u]));
}

float4 loadFloat4(uint streamOffset, uint vertex)
{
    const uint word = (streamOffset >> 2) + vertex * 4u;
    return asfloat(uint4(sGeometry[word], sGeometry[word + 1u], sGeometry[word + 2u], sGeometry[word + 3u]));
}

float2 loadFloat2(uint streamOffset, uint vertex)
{
    const uint word = (streamOffset >> 2) + vertex * 2u;
    return asfloat(uint2(sGeometry[word], sGeometry[word + 1u]));
}

bool hasTexCoordStream(uint channel)
{
    return (pcAttributeMask() & (kHasTexCoord0 << channel)) != 0u;
}

struct GeometryPuller : IVertexSource
{
    MeshInstanceData meshInstance;
    uint subInstance;

    MeshInstanceData loadMeshInstance()
    {
        return meshInstance;
    }

    uint loadSubInstanceIndex()
    {
        return subInstance;
    }

    float3 loadPosition(uint vertexIndex)
    {
        return loadFloat3(PC.positionOffset, vertexIndex);
    }

    float3 loadNormal(uint vertexIndex)
    {
        if ((pcAttributeMask() & kHasNormal) != 0u)
            return loadFloat3(PC.normalOffset, vertexIndex);
        return float3(0, 0, 1);
    }

    float4 loadTangent(uint vertexIndex)
    {
        if ((pcAttributeMask() & kHasTangent) != 0u)
            return loadFloat4(PC.tangentOffset, vertexIndex);
        return float4(1, 0, 0, 1);
    }

    bool hasBoneGroup(uint group)
    {
        return (pcAttributeMask() & (kHasBoneWeight0 << group)) != 0u;
    }

    uint4 loadBoneIndices(uint group, uint vertexIndex)
    {
        if (!hasBoneGroup(group))
            return uint4(0, 0, 0, 0);
        const uint word = (PC.extraStreamOffsets[group * 2u] >> 2) + vertexIndex * 4u;
        return uint4(sGeometry[word], sGeometry[word + 1u], sGeometry[word + 2u], sGeometry[word + 3u]);
    }

    float4 loadBoneWeights(uint group, uint vertexIndex)
    {
        if (!hasBoneGroup(group))
            return group == 0u ? float4(1, 0, 0, 0) : float4(0, 0, 0, 0);
        return loadFloat4(PC.extraStreamOffsets[group * 2u + 1u], vertexIndex);
    }

    float4 loadColor(uint vertexIndex)
    {
        if ((pcAttributeMask() & kHasColor) != 0u)
            return loadFloat4(PC.colorOffset, vertexIndex);
        return float4(1);
    }

    float2 loadTexCoord(uint channel, uint vertexIndex)
    {
        for (int c = int(channel); c >= 0; --c)
        {
            if (hasTexCoordStream(uint(c)))
                return loadFloat2(PC.texCoordOffsets[c], vertexIndex);
        }
        return float2(0, 0);
    }
};
#endif

float3 encodeSRGB(float3 linearColor)
{
    float3 low = 12.92 * linearColor;
    float3 high = 1.055 * pow(max(linearColor, 0.0), 1.0 / 2.4) - 0.055;
    return select(linearColor <= 0.0031308, low, high);
}

void evaluateVertexOffsets(
    GeometryPuller puller,
    uint vertexIndex,
    VertexGeometry geo,
    InstanceData instanceData,
    float4x4 objectToView,
    float4x4 prevObjectToView,
    out float3 offsetVS,
    out float3 prevOffsetVS
)
{
    offsetVS = float3(0, 0, 0);
    prevOffsetVS = float3(0, 0, 0);
#if HAS_VPO
    VertexPositionOffsetInput vpoi;
    vpoi.positionOS = geo.position;
    vpoi.normalOS = geo.normal;
    vpoi.tangentOS = geo.tangent;
    vpoi.time = uFrameData.wrappedTime;
    vpoi.objectToWorld = instanceData.objectToWorld;
    vpoi.color = puller.loadColor(vertexIndex);
    vpoi.texCoords[0] = puller.loadTexCoord(0, vertexIndex);
    vpoi.texCoords[1] = puller.loadTexCoord(1, vertexIndex);
    vpoi.texCoords[2] = puller.loadTexCoord(2, vertexIndex);
    vpoi.texCoords[3] = puller.loadTexCoord(3, vertexIndex);
    const float3 positionRWS = mul(uViewData.worldToViewRot, mul(float4(geo.position, 1), objectToView).xyz);
    vpoi.positionRWS = positionRWS;
    vpoi.positionWS = addWorldOffset(uViewData.cameraOrigin, positionRWS);
    const float3 offsetWS = RESOLVE_VALUE(evaluateVertexPositionOffset(vpoi));
    offsetVS = mul(offsetWS, uViewData.worldToViewRot);

#if TIME_DEPENDENT_VPO
    VertexPositionOffsetInput prevVpoi = vpoi;
    prevVpoi.time = uFrameData.prevWrappedTime;
    prevVpoi.objectToWorld = instanceData.prevObjectToWorld;
    const float3 prevPositionRWS = mul(uViewData.prevWorldToViewRot, mul(float4(getPrevPosition(puller, vertexIndex), 1), prevObjectToView).xyz);
    prevVpoi.positionRWS = prevPositionRWS;
    prevVpoi.positionWS = addWorldOffset(uViewData.prevCameraOrigin, prevPositionRWS);
    prevOffsetVS = mul(RESOLVE_VALUE(evaluateVertexPositionOffset(prevVpoi)), uViewData.prevWorldToViewRot);
#else
    prevOffsetVS = mul(offsetWS, uViewData.prevWorldToViewRot);
#endif
#endif
}

[shader("compute")]
[numthreads(64, 1, 1)]
#if RHI_BACKEND == RHI_BACKEND_VULKAN && (!RESOLVE_GRAD || RESOLVE_DERIVATIVE_ANALYSIS)
[DerivativeGroupLinear]
#endif
void ComputeMain(uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
#if RHI_BACKEND == RHI_BACKEND_WEBGPU && !RESOLVE_GRAD
    gQuadLane = groupIndex & 3u;
#endif

#if RESOLVE_VG
    const uint linearThreadId = (groupId.y * 32768u + groupId.x) * 64u + groupIndex;
    const uint count = VGBinCounts[PC.binIndex];
#if RESOLVE_GRAD
    if (linearThreadId >= count) return;
    const uint2 pixel = VGBinItems[VGBinOffsets[PC.binIndex] + linearThreadId];
    const uint sourceVis = VGVBuffer.Load(int3(pixel, 0));
    if (sourceVis == 0u) return;
    const bool belongs = true;
#else
    const bool validQuad = (linearThreadId >> 2u) < count;
    const uint itemIndex = validQuad ? (linearThreadId >> 2u) : 0u;
    const uint2 origin = VGBinItems[VGBinOffsets[PC.binIndex] + itemIndex];
    const uint2 pixel = origin + uint2(groupIndex & 1u, (groupIndex >> 1u) & 1u);
    const bool inBounds = all(pixel < uint2(uViewData.resolution.xy));
    uint vis = 0u;
    if (validQuad && inBounds) vis = VGVBuffer.Load(int3(pixel, 0));
    const bool belongs = validQuad && inBounds && vgBelongs(vis);
    const uint belongsBit = belongs ? 1u : 0u;
    const uint belongsX = QuadReadAcrossX(belongsBit);
    const uint belongsY = QuadReadAcrossY(belongsBit);
    const uint belongsDiagonal = QuadReadAcrossDiagonal(belongsBit);
    const uint visX = QuadReadAcrossX(vis);
    const uint visY = QuadReadAcrossY(vis);
    const uint visDiagonal = QuadReadAcrossDiagonal(vis);
    uint sourceVis = belongs ? vis : (belongsX != 0u ? visX : (belongsY != 0u ? visY : visDiagonal));
    if ((belongsBit | belongsX | belongsY | belongsDiagonal) == 0u)
    {
        const uint2 fallback = VGBinItems[VGBinOffsets[PC.binIndex]];
        for (uint i = 0u; i < 4u; ++i)
        {
            const uint2 p = fallback + uint2(i & 1u, i >> 1u);
            if (all(p < uint2(uViewData.resolution.xy)))
            {
                const uint candidate = VGVBuffer.Load(int3(p, 0));
                if (vgBelongs(candidate)) sourceVis = candidate;
            }
        }
    }
    if (sourceVis == 0u) return;
#endif
    const uint2 visible = VGVisibleMeshlets[(sourceVis >> kVisBufferTriangleBits) - 1u];
    const uint pageBase = getPageBase(visible.y >> 8u);
    const uint meshletCount = getPageMeshletCount(pageBase);
    const uint meshlet = visible.y & 255u;
    const uint4 row0 = loadMeshletRow(pageBase, meshletCount, 0u, meshlet);
    const uint4 row1 = loadMeshletRow(pageBase, meshletCount, 1u, meshlet);
    const uint4 row5 = loadMeshletRow(pageBase, meshletCount, 5u, meshlet);
    const uint triangle = sourceVis & ((1u << kVisBufferTriangleBits) - 1u);
    const uint3 vertexIndices = uint3(decodeTriangleVertexIndex(pageBase, row0, row1, triangle, 0u),
        decodeTriangleVertexIndex(pageBase, row0, row1, triangle, 1u), decodeTriangleVertexIndex(pageBase, row0, row1, triangle, 2u));
    const uint instanceIndex = VGInstances[visible.x].instanceIndex;
    const InstanceData instanceData = sInstanceData[instanceIndex];
    MeshInstanceData meshInstance;
    meshInstance.instanceIndex = instanceIndex;
    meshInstance.meshShapeDataOffset = 0u;
    meshInstance.cardRangeSlotBase = 0u;
    meshInstance.boneMatrixRangeBase = 0u;
    meshInstance.prevBoneMatrixRangeBase = 0u;
    meshInstance.padding = 0u;
    meshInstance.splineIntervalBase = 0u;
    meshInstance.flags = 0u;
    GeometryPuller puller;
    puller.pageBase = pageBase;
    puller.row0 = row0;
    puller.row1 = row1;
    puller.row5 = row5;
    puller.meshInstance = meshInstance;
    puller.subInstance = 0u;
#else
    // 连续 4 个线程构成一个 quad, 按 Z 序摆成 2x2 像素
    const uint2 localPixel = uint2(
        (groupIndex & 1u) | (((groupIndex >> 2) & 1u) << 1) | (((groupIndex >> 4) & 1u) << 2),
        ((groupIndex >> 1) & 1u) | (((groupIndex >> 3) & 1u) << 1) | (((groupIndex >> 5) & 1u) << 2));
    const uint2 pixel = groupId.xy * 8u + localPixel;
    const bool inBounds = all(pixel < uint2(uViewData.resolution.xy));

    uint2 visValue = uint2(0xFFFFFFFFu, 0xFFFFFFFFu);
    if (inBounds)
        visValue = sVisBuffer.Load(int3(int2(pixel), 0));

    bool belongs = false;
    if (visValue.x != 0xFFFFFFFFu)
    {
        const uint sectionIndex = unpackVisSectionIndex(visValue.y);
        belongs = (sectionIndex == pcSectionIndex());
    }

#if RESOLVE_GRAD
    if (!belongs)
        return;
    const uint2 sourceVis = visValue;
#else
    // quad 内只要有一个 lane 属于本次 dispatch, 整个 quad 就都要跑, 否则隐式导数会错
    const uint belongsBit = belongs ? 1u : 0u;
    const uint belongsX = QuadReadAcrossX(belongsBit);
    const uint belongsY = QuadReadAcrossY(belongsBit);
    const uint belongsDiagonal = QuadReadAcrossDiagonal(belongsBit);
    if ((belongsBit | belongsX | belongsY | belongsDiagonal) == 0u)
        return;

    // 不属于本次 dispatch 的 lane 借用邻居的三角形, 在三角形所在平面上外推自己的像素
    const uint2 visX = uint2(QuadReadAcrossX(visValue.x), QuadReadAcrossX(visValue.y));
    const uint2 visY = uint2(QuadReadAcrossY(visValue.x), QuadReadAcrossY(visValue.y));
    const uint2 visDiagonal = uint2(QuadReadAcrossDiagonal(visValue.x), QuadReadAcrossDiagonal(visValue.y));
    uint2 sourceVis = visDiagonal;
    if (belongs)
        sourceVis = visValue;
    else if (belongsX != 0u)
        sourceVis = visX;
    else if (belongsY != 0u)
        sourceVis = visY;
#endif

    const uint sourceMeshInstanceIndex = unpackMeshInstanceIndex(sourceVis.x);
    const uint primitiveId = unpackVisPrimitiveId(sourceVis.y);
    const MeshInstanceData meshInstance = sMeshInstanceData[sourceMeshInstanceIndex];
    const InstanceData instanceData = sInstanceData[meshInstance.instanceIndex];

    const uint firstSlot = primitiveId * 3u;
    const uint3 vertexIndices = uint3(
        loadVertexIndex(firstSlot),
        loadVertexIndex(firstSlot + 1u),
        loadVertexIndex(firstSlot + 2u));
#endif

    float4x4 objectToView;
    calculateObjectToView(
        instanceData.objectToWorld,
        uViewData.worldToViewRot,
        uViewData.cameraOrigin,
        objectToView
    );
    float4x4 prevObjectToView;
    calculateObjectToView(
        instanceData.prevObjectToWorld,
        uViewData.prevWorldToViewRot,
        uViewData.prevCameraOrigin,
        prevObjectToView
    );

#if !RESOLVE_VG
    GeometryPuller puller;
    puller.meshInstance = meshInstance;
    puller.subInstance = unpackSubInstanceIndex(sourceVis.x);
#endif
    const VertexGeometry geo0 = getVertexGeometry(puller, vertexIndices.x);
    const VertexGeometry geo1 = getVertexGeometry(puller, vertexIndices.y);
    const VertexGeometry geo2 = getVertexGeometry(puller, vertexIndices.z);
    float3 offsetVS0, offsetVS1, offsetVS2;
    float3 prevOffsetVS0, prevOffsetVS1, prevOffsetVS2;
    evaluateVertexOffsets(puller, vertexIndices.x, geo0, instanceData, objectToView, prevObjectToView, offsetVS0, prevOffsetVS0);
    evaluateVertexOffsets(puller, vertexIndices.y, geo1, instanceData, objectToView, prevObjectToView, offsetVS1, prevOffsetVS1);
    evaluateVertexOffsets(puller, vertexIndices.z, geo2, instanceData, objectToView, prevObjectToView, offsetVS2, prevOffsetVS2);

    const float4 clip0 = mul(float4(ADD_VERTEX_OFFSET(mul(float4(geo0.position, 1), objectToView).xyz, offsetVS0), 1), uViewData.viewToClip);
    const float4 clip1 = mul(float4(ADD_VERTEX_OFFSET(mul(float4(geo1.position, 1), objectToView).xyz, offsetVS1), 1), uViewData.viewToClip);
    const float4 clip2 = mul(float4(ADD_VERTEX_OFFSET(mul(float4(geo2.position, 1), objectToView).xyz, offsetVS2), 1), uViewData.viewToClip);

    // 像素行 0 对应 NDC y = +1(视口高度为负)
    const float2 pixelNdc = float2(
        (float(pixel.x) + 0.5) * uViewData.resolution.z * 2.0 - 1.0,
        1.0 - (float(pixel.y) + 0.5) * uViewData.resolution.w * 2.0);
#if RESOLVE_GRAD
    // 种子是一个像素对应的 NDC 位移
    const GradFloat2 pixelNdcSeed = GradFloat2.make(
        pixelNdc,
        float2(2.0 * uViewData.resolution.z, 0.0),
        float2(0.0, -2.0 * uViewData.resolution.w));
#else
    const float2 pixelNdcSeed = pixelNdc;
#endif
    const ResolveLambda lambda = computeBarycentrics(clip0, clip1, clip2, pixelNdcSeed);

    // 齐次行列式的符号等于 NDC 有向面积乘 w0*w1*w2, 三角形跨近平面(w<0)时也不会翻
    const float facingDet = clip0.x * (clip1.y * clip2.w - clip2.y * clip1.w)
        - clip0.y * (clip1.x * clip2.w - clip2.x * clip1.w)
        + clip0.w * (clip1.x * clip2.y - clip2.x * clip1.y);
    const bool isFrontFace = facingDet > 0.0;

    const float3 positionOS = RESOLVE_VALUE(interpolate3(geo0.position, geo1.position, geo2.position, lambda));
    const float3 prevPositionOS = RESOLVE_VALUE(interpolate3(
        getPrevPosition(puller, vertexIndices.x),
        getPrevPosition(puller, vertexIndices.y),
        getPrevPosition(puller, vertexIndices.z),
        lambda));
    const float3 positionVS = ADD_VERTEX_OFFSET(mul(float4(positionOS, 1), objectToView).xyz, RESOLVE_VALUE(interpolate3(offsetVS0, offsetVS1, offsetVS2, lambda)));

    MaterialInput mi = buildMaterialInput(
        lambda, puller, vertexIndices, geo0, geo1, geo2, instanceData, meshInstance.instanceIndex, puller.subInstance, isFrontFace, objectToView, offsetVS0, offsetVS1, offsetVS2
#if MATERIAL_USAGE == MATERIAL_USAGE_SPLINE_MESH
        , getSplineMaterialData(puller, vertexIndices.x), getSplineMaterialData(puller, vertexIndices.y), getSplineMaterialData(puller, vertexIndices.z)
#endif
    );
    MaterialOutput mo;
    evaluateMaterial(mi, mo);

#if !RESOLVE_GRAD
    if (!belongs)
        return;
#endif

    const float3 tangentWS = RESOLVE_VALUE(mi.tangentWS).xyz;
    const float3 geometryNormalWS = RESOLVE_VALUE(mi.normalWS);
    const float3 bitangentWS = normalize(cross(geometryNormalWS, tangentWS)) * RESOLVE_VALUE(mi.tangentWS).w;
    const float3x3 tangentToWorld = float3x3(tangentWS, bitangentWS, geometryNormalWS);
#if TANGENT_SPACE_NORMAL
    const float3 normalWS = normalize(mul(RESOLVE_VALUE(mo.normal), tangentToWorld));
#else
    const float3 normalWS = normalize(RESOLVE_VALUE(mo.normal));
#endif

    sSceneColor.Store(pixel, float4(RESOLVE_VALUE(mo.emissive) * getPreExposure(uViewData), 1.0));

#if IS_ANISOTROPIC
    #if TANGENT_SPACE_NORMAL
        float3 anisotropyTangentWS = mul(RESOLVE_VALUE(mo.anisotropyTangent), tangentToWorld);
    #else
        float3 anisotropyTangentWS = RESOLVE_VALUE(mo.anisotropyTangent);
    #endif
    float anisotropyStrength = RESOLVE_VALUE(mo.anisotropy);
#else
    float3 anisotropyTangentWS = tangentToWorld[0];
    float anisotropyStrength = 0.0;
#endif
    sGBufferA.Store(pixel, encodeGBufferNormal(normalWS));

#if SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
    sGBufferB.Store(pixel, float4(
        RESOLVE_VALUE(mo.metallic), RESOLVE_VALUE(mo.roughness), RESOLVE_VALUE(mo.specular),
        packShadingModelByte(mo.shadingModel, IS_ANISOTROPIC != 0) / 255.0
    ));
#else
    sGBufferB.Store(pixel, float4(
        RESOLVE_VALUE(mo.metallic), RESOLVE_VALUE(mo.roughness), RESOLVE_VALUE(mo.specular),
        packShadingModelByte(ShadingModel(SHADING_MODEL), IS_ANISOTROPIC != 0) / 255.0
    ));
#endif
    sGBufferC.Store(pixel, float4(encodeSRGB(RESOLVE_VALUE(mo.baseColor)), RESOLVE_VALUE(mo.occlusion)));

    float4 gbufferD = float4(0, 0, 0, 0);
#if SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
    if (mo.shadingModel == ShadingModel::Clear_Coat)
    {
    #if TANGENT_SPACE_NORMAL
        float3 clearCoatNormalWS = normalize(mul(RESOLVE_VALUE(mo.clearCoatNormal), tangentToWorld));
    #else
        float3 clearCoatNormalWS = normalize(RESOLVE_VALUE(mo.clearCoatNormal));
    #endif
        sGBufferA.Store(pixel, encodeGBufferNormal(clearCoatNormalWS));
        gbufferD = float4(RESOLVE_VALUE(mo.clearCoat), RESOLVE_VALUE(mo.clearCoatRoughness),
            encodeBaseNormalDelta(normalWS, clearCoatNormalWS));
    }
    else if (mo.shadingModel == ShadingModel::Sheen)
    {
        gbufferD = float4(sqrt(saturate(RESOLVE_VALUE(mo.sheenColor))), saturate(RESOLVE_VALUE(mo.sheenRoughness)));
    }
#elif SHADING_MODEL == SHADING_MODEL_CLEAR_COAT
    #if TANGENT_SPACE_NORMAL
        float3 clearCoatNormalWS = normalize(mul(RESOLVE_VALUE(mo.clearCoatNormal), tangentToWorld));
    #else
        float3 clearCoatNormalWS = normalize(RESOLVE_VALUE(mo.clearCoatNormal));
    #endif
    sGBufferA.Store(pixel, encodeGBufferNormal(clearCoatNormalWS));
    gbufferD = float4(RESOLVE_VALUE(mo.clearCoat), RESOLVE_VALUE(mo.clearCoatRoughness),
        encodeBaseNormalDelta(normalWS, clearCoatNormalWS));
#elif SHADING_MODEL == SHADING_MODEL_SHEEN
    gbufferD = float4(sqrt(saturate(RESOLVE_VALUE(mo.sheenColor))), saturate(RESOLVE_VALUE(mo.sheenRoughness)));
#endif
    sGBufferD.Store(pixel, gbufferD);

    sGBufferE.Store(pixel, encodeAnisotropy(anisotropyTangentWS, normalWS, anisotropyStrength));

    const float3 prevPositionVS = ADD_VERTEX_OFFSET(mul(float4(prevPositionOS, 1), prevObjectToView).xyz, RESOLVE_VALUE(interpolate3(prevOffsetVS0, prevOffsetVS1, prevOffsetVS2, lambda)));
    const float4 currPositionCS = mul(float4(positionVS, 1), uViewData.viewToClipUnjittered);
    const float4 prevPositionCS = mul(float4(prevPositionVS, 1), uViewData.prevViewToClipUnjittered);

    float rcpCurrW = 1.0 / currPositionCS.w;
    float rcpPrevW = 1.0 / prevPositionCS.w;
    float3 velocity = (currPositionCS.xyz - prevPositionCS.xyz) * rcpCurrW
        + prevPositionCS.xyz * (rcpCurrW - rcpPrevW);
    sVelocity.Store(pixel, encodeVelocity(velocity));
}
