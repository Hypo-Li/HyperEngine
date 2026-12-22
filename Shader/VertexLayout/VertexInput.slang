#pragma once

#include <Common/Binding.slang>

struct VSInput
{
#if VERTEX_PROCEDURAL
    uint vertexID : SV_VertexID;
#else
#if VERTEX_HAS_POSITION
    float3 position : POSITION;
#endif
#if VERTEX_HAS_NORMAL
    float3 normal : NORMAL;
#endif
#if VERTEX_HAS_TANGENT
    float4 tangent : TANGENT;
#endif
#if VERTEX_HAS_COLOR
    float4 color : COLOR;
#endif
#if VERTEX_HAS_TEXCOORD0
    float2 texCoord0 : TEXCOORD0;
#endif
#if VERTEX_HAS_TEXCOORD1
    float2 texCoord1 : TEXCOORD1;
#endif
#if VERTEX_HAS_TEXCOORD2
    float2 texCoord2 : TEXCOORD2;
#endif
#if VERTEX_HAS_TEXCOORD3
    float2 texCoord3 : TEXCOORD3;
#endif
#if VERTEX_HAS_BONE_WEIGHT0
    uint4 bone0 : BLENDINDICES0;
    float4 weight0 : BLENDWEIGHT0;
#endif
#if VERTEX_HAS_BONE_WEIGHT1
    uint4 bone1 : BLENDINDICES1;
    float4 weight1 : BLENDWEIGHT1;
#endif
#endif
    uint instanceID : SV_VulkanInstanceID;
};

struct VertexGeometry
{
    float3 position;
    float3 normal;
    float4 tangent;
};

[[vk::binding(0, 3)]]
StructuredBuffer<InstanceData> sInstanceData;

// draw-call 内实例号(SV_InstanceID)到各布局自己的实例记录下标的重映射表, 每个 draw pass 当帧重建当帧读
[[vk::binding(1, 3)]]
StructuredBuffer<uint> sIndices;

#if !VERTEX_PROCEDURAL
interface IVertexSource
{
    float3 loadPosition(uint vertexIndex);
    float3 loadNormal(uint vertexIndex);
    float4 loadTangent(uint vertexIndex);
    bool hasBoneGroup(uint group);
    uint4 loadBoneIndices(uint group, uint vertexIndex);
    float4 loadBoneWeights(uint group, uint vertexIndex);
    float4 loadColor(uint vertexIndex);
    // 请求的通道不存在时返回编号更小的最近一个存在通道, 都不存在返回 0
    float2 loadTexCoord(uint channel, uint vertexIndex);
    MeshInstanceData loadMeshInstance();
    uint loadSubInstanceIndex();
}

[[vk::binding(2, 3)]]
StructuredBuffer<MeshInstanceData> sMeshInstanceData;

uint getInstanceIndex(in VSInput vsi)
{
    return sMeshInstanceData[sIndices[vsi.instanceID * 2u]].instanceIndex;
}

uint getSubInstanceIndex(in VSInput vsi)
{
    return vsi.loadSubInstanceIndex();
}

extension VSInput : IVertexSource
{
    [ForceInline]
    float3 loadPosition(uint vertexIndex)
    {
#if VERTEX_HAS_POSITION
        return this.position;
#else
        return float3(0);
#endif
    }

    [ForceInline]
    float3 loadNormal(uint vertexIndex)
    {
#if VERTEX_HAS_NORMAL
        return this.normal;
#else
        return float3(0, 0, 1);
#endif
    }

    [ForceInline]
    float4 loadTangent(uint vertexIndex)
    {
#if VERTEX_HAS_TANGENT
        return this.tangent;
#else
        return float4(1, 0, 0, 1);
#endif
    }

    [ForceInline]
    bool hasBoneGroup(uint group)
    {
        if (group == 0)
            return VERTEX_HAS_BONE_WEIGHT0 != 0;
        return VERTEX_HAS_BONE_WEIGHT1 != 0;
    }

    [ForceInline]
    uint4 loadBoneIndices(uint group, uint vertexIndex)
    {
#if VERTEX_HAS_BONE_WEIGHT0
        if (group == 0)
            return this.bone0;
#endif
#if VERTEX_HAS_BONE_WEIGHT1
        if (group == 1)
            return this.bone1;
#endif
        return uint4(0, 0, 0, 0);
    }

    [ForceInline]
    float4 loadBoneWeights(uint group, uint vertexIndex)
    {
#if VERTEX_HAS_BONE_WEIGHT0
        if (group == 0)
            return this.weight0;
#else
        if (group == 0)
            return float4(1, 0, 0, 0);
#endif
#if VERTEX_HAS_BONE_WEIGHT1
        if (group == 1)
            return this.weight1;
#endif
        return float4(0, 0, 0, 0);
    }

    [ForceInline]
    float4 loadColor(uint vertexIndex)
    {
#if VERTEX_HAS_COLOR
        return this.color;
#else
        return float4(1);
#endif
    }

    [ForceInline]
    float2 loadTexCoord(uint channel, uint vertexIndex)
    {
        float2 result = float2(0);
#if VERTEX_HAS_TEXCOORD0
        result = this.texCoord0;
#endif
#if VERTEX_HAS_TEXCOORD1
        if (channel >= 1)
            result = this.texCoord1;
#endif
#if VERTEX_HAS_TEXCOORD2
        if (channel >= 2)
            result = this.texCoord2;
#endif
#if VERTEX_HAS_TEXCOORD3
        if (channel >= 3)
            result = this.texCoord3;
#endif
        return result;
    }

    [ForceInline]
    MeshInstanceData loadMeshInstance()
    {
        return sMeshInstanceData[sIndices[this.instanceID * 2u]];
    }

    [ForceInline]
    uint loadSubInstanceIndex()
    {
        return sIndices[this.instanceID * 2u + 1u];
    }
};
#endif
