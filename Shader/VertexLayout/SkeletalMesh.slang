#pragma once

#include <Common/Binding.slang>
#include <VertexLayout/VertexInput.slang>

[[vk::binding(3, 3)]]
StructuredBuffer<float3x4> sSkinningMatrixTable;

#define DRAW_BINDING_COUNT 4

static const float3x4 kIdentitySkinningMatrix = float3x4(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0);

// 跟 hyp::kInvalidBoneMatrixRangeBase(SceneProxyData.h)必须保持一致
static const uint kInvalidBoneMatrixRangeBase = 0xFFFFFFFFu;

// 每列的 .w 存的是平移的对应分量
[ForceInline]
float3x4 computeSkinningMatrix<S : IVertexSource>(S src, uint vertexIndex, uint boneMatrixRangeBase)
{
    if (boneMatrixRangeBase == kInvalidBoneMatrixRangeBase)
        return kIdentitySkinningMatrix;

    float3x4 result = float3x4(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    uint4 bone0 = src.loadBoneIndices(0, vertexIndex);
    float4 weight0 = src.loadBoneWeights(0, vertexIndex);
    for (int k = 0; k < 4; ++k)
    {
        float3x4 m = sSkinningMatrixTable[boneMatrixRangeBase + bone0[k]];
        result[0] += weight0[k] * m[0];
        result[1] += weight0[k] * m[1];
        result[2] += weight0[k] * m[2];
    }
    if (src.hasBoneGroup(1))
    {
        uint4 bone1 = src.loadBoneIndices(1, vertexIndex);
        float4 weight1 = src.loadBoneWeights(1, vertexIndex);
        for (int k = 0; k < 4; ++k)
        {
            float3x4 m = sSkinningMatrixTable[boneMatrixRangeBase + bone1[k]];
            result[0] += weight1[k] * m[0];
            result[1] += weight1[k] * m[1];
            result[2] += weight1[k] * m[2];
        }
    }
    return result;
}

[ForceInline]
VertexGeometry getVertexGeometry<S : IVertexSource>(S src, uint vertexIndex = 0)
{
    const MeshInstanceData mi = src.loadMeshInstance();
    VertexGeometry geo;
    float3x4 skin = computeSkinningMatrix(src, vertexIndex, mi.boneMatrixRangeBase);
    float3 skinTranslation = float3(skin[0].w, skin[1].w, skin[2].w);
    geo.position = mul(src.loadPosition(vertexIndex), skin).xyz + skinTranslation;
    geo.normal = mul(src.loadNormal(vertexIndex), skin).xyz;
    const float4 tangent = src.loadTangent(vertexIndex);
    geo.tangent = float4(mul(tangent.xyz, skin).xyz, tangent.w);
    return geo;
}

[ForceInline]
float3 getPrevPosition<S : IVertexSource>(S src, uint vertexIndex = 0)
{
    const MeshInstanceData mi = src.loadMeshInstance();
    float3x4 prevSkin = computeSkinningMatrix(src, vertexIndex, mi.prevBoneMatrixRangeBase);
    return mul(src.loadPosition(vertexIndex), prevSkin).xyz + float3(prevSkin[0].w, prevSkin[1].w, prevSkin[2].w);
}

MaterialOutput makeMaterialOutput(in MaterialInput mi)
{
    return MaterialOutput();
}
