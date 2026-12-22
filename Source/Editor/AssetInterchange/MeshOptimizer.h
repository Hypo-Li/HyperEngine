#pragma once
#include <Engine/Mesh/Mesh.h>
#include <span>
#include <vector>

namespace hyp::ed
{
    // 索引须为有效的三角形列表。蒙皮网格只移除重复索引的三角形。
    size_t removeDegenerateTriangles(std::span<const float3> positions, std::vector<uint32_t>& indices, bool isSkinned);

    void optimizeMeshLODDesc(Mesh::LODDesc& desc);
}
