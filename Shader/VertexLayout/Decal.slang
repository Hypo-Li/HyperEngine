#pragma once

#ifndef VERTEX_PROCEDURAL
#define VERTEX_PROCEDURAL 1
#endif

#include <VertexLayout/VertexInput.slang>

// 表里存的直接是 InstanceData 下标, 不像 StaticMesh.slang 那样再经过 sMeshInstanceData
uint getInstanceIndex(in VSInput vsi)
{
    return sIndices[vsi.instanceID * 2u];
}

// 单位立方体 [-1, 1]^3 的角点按 (x, y, z) 各一位编号, 12 个三角形从外面看是逆时针
static const uint kBoxIndices[36] = {
    1, 3, 7,  1, 7, 5,
    0, 4, 6,  0, 6, 2,
    2, 6, 7,  2, 7, 3,
    0, 1, 5,  0, 5, 4,
    4, 5, 7,  4, 7, 6,
    0, 2, 3,  0, 3, 1
};

VertexGeometry getVertexGeometry(in VSInput vsi)
{
    const uint corner = kBoxIndices[vsi.vertexID];

    VertexGeometry geo;
    geo.position = float3(
        (corner & 1u) != 0u ? 1.0 : -1.0,
        (corner & 2u) != 0u ? 1.0 : -1.0,
        (corner & 4u) != 0u ? 1.0 : -1.0
    );
    geo.normal = float3(0, 0, 1);
    geo.tangent = float4(1, 0, 0, 1);
    return geo;
}
