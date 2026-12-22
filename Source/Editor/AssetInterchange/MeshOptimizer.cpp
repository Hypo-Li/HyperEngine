#include "MeshOptimizer.h"

#include <meshoptimizer.h>

#include <vector>

namespace hyp::ed
{

size_t removeDegenerateTriangles(std::span<const float3> positions, std::vector<uint32_t>& indices, bool isSkinned)
{
    size_t writeIndex = 0;
    for (size_t i = 0; i < indices.size(); i += 3)
    {
        const uint32_t a = indices[i];
        const uint32_t b = indices[i + 1];
        const uint32_t c = indices[i + 2];
        bool degenerate = a == b || b == c || c == a;
        if (!isSkinned && !degenerate)
        {
            const glm::dvec3 ab = glm::dvec3(positions[b]) - glm::dvec3(positions[a]);
            const glm::dvec3 ac = glm::dvec3(positions[c]) - glm::dvec3(positions[a]);
            const glm::dvec3 cross = glm::cross(ab, ac);
            degenerate = cross.x == 0.0 && cross.y == 0.0 && cross.z == 0.0;
        }
        if (!degenerate)
        {
            indices[writeIndex++] = a;
            indices[writeIndex++] = b;
            indices[writeIndex++] = c;
        }
    }
    const size_t removedTriangles = (indices.size() - writeIndex) / 3;
    indices.resize(writeIndex);
    return removedTriangles;
}

void optimizeMeshLODDesc(Mesh::LODDesc& desc)
{
    const size_t vertexCount = desc.vertexCount;
    const size_t indexCount = desc.indices.size();
    if (vertexCount == 0 || indexCount == 0)
        return;

    std::vector<meshopt_Stream> meshoptStreams;
    meshoptStreams.reserve(desc.vertexAttributes.size());
    size_t offset = 0;
    for (const VertexAttribute& attribute : desc.vertexAttributes)
    {
        meshoptStreams.push_back({ desc.vertexData.data() + offset, attribute.stride, attribute.stride });
        offset += static_cast<size_t>(attribute.stride) * vertexCount;
    }

    std::vector<uint32_t> weldRemap(vertexCount);
    const size_t uniqueVertexCount = meshopt_generateVertexRemapMulti(
        weldRemap.data(), desc.indices.data(), indexCount, vertexCount, meshoptStreams.data(), meshoptStreams.size());

    std::vector<uint32_t> indices(indexCount);
    meshopt_remapIndexBuffer(indices.data(), desc.indices.data(), indexCount, weldRemap.data());

    for (const Mesh::Section& section : desc.sections)
        meshopt_optimizeVertexCache(indices.data() + section.firstIndex, indices.data() + section.firstIndex, section.indexCount, uniqueVertexCount);

    std::vector<uint32_t> fetchRemap(uniqueVertexCount);
    const size_t finalVertexCount = meshopt_optimizeVertexFetchRemap(fetchRemap.data(), indices.data(), indexCount, uniqueVertexCount);
    meshopt_remapIndexBuffer(desc.indices.data(), indices.data(), indexCount, fetchRemap.data());

    std::vector<uint32_t> composedRemap(vertexCount);
    for (size_t v = 0; v < vertexCount; ++v)
        composedRemap[v] = weldRemap[v] == ~0u ? ~0u : fetchRemap[weldRemap[v]];

    size_t finalByteCount = 0;
    for (const VertexAttribute& attribute : desc.vertexAttributes)
        finalByteCount += static_cast<size_t>(attribute.stride) * finalVertexCount;

    std::vector<uint8_t> vertexData(finalByteCount);
    size_t srcOffset = 0;
    size_t dstOffset = 0;
    for (const VertexAttribute& attribute : desc.vertexAttributes)
    {
        meshopt_remapVertexBuffer(vertexData.data() + dstOffset, desc.vertexData.data() + srcOffset, vertexCount, attribute.stride, composedRemap.data());
        srcOffset += static_cast<size_t>(attribute.stride) * vertexCount;
        dstOffset += static_cast<size_t>(attribute.stride) * finalVertexCount;
    }

    desc.vertexData = std::move(vertexData);
    desc.vertexCount = static_cast<uint32_t>(finalVertexCount);
}

}
