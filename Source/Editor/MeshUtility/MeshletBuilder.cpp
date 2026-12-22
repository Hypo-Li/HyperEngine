#include "MeshletBuilder.h"
#include "MeshSimplifier.h"

#include <meshoptimizer.h>

#include <glm/glm.hpp>

#include <Core/Common/LogSystem.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <execution>
#include <limits>
#include <map>
#include <numeric>
#include <thread>
#include <tuple>
#include <unordered_map>

namespace hyp::ed
{
    namespace
    {
        constexpr size_t kMaxMeshletVertices = 255;
        constexpr size_t kMinMeshletTriangles = 124;
        constexpr size_t kMaxMeshletTriangles = vg::kMaxMeshletTriangles;
        constexpr float kConeWeight = 0.5f;
        constexpr float kSplitFactor = 1.0f;
        constexpr size_t kTargetGroupSize = 24;
        constexpr size_t kMaxGroupSize = 32;
        constexpr uint32_t kNewVertexFlag = 0x80000000u;
        constexpr uint32_t kInvalidVertexIndex = ~0u;
        constexpr size_t kLeafChunkTriangles = 1u << 21;
        constexpr size_t kMaxParallelThreads = 32;
        constexpr uint32_t kMaxLevels = 32;
        constexpr float kRootParentLodError = 1e10f;

        // 叶子层按三角形序号切块只是为了并行分簇, 块边界没有空间含义。
        size_t chooseLeafChunkCount(size_t triangleCount)
        {
            const size_t bySize = std::max<size_t>(1, (triangleCount + kLeafChunkTriangles - 1) / kLeafChunkTriangles);
            const size_t byThreads = std::max<size_t>(1, std::thread::hardware_concurrency());
            return std::min({ bySize, byThreads, kMaxParallelThreads });
        }

        float elapsedSeconds(std::chrono::steady_clock::time_point start)
        {
            return std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
        }

        Spheref computeBoundingSphere(std::span<const float3> points)
        {
            uint32_t minIndex[3] = { 0, 0, 0 };
            uint32_t maxIndex[3] = { 0, 0, 0 };
            for (uint32_t i = 0; i < points.size(); ++i)
            {
                for (uint32_t k = 0; k < 3; ++k)
                {
                    minIndex[k] = points[i][k] < points[minIndex[k]][k] ? i : minIndex[k];
                    maxIndex[k] = points[i][k] > points[maxIndex[k]][k] ? i : maxIndex[k];
                }
            }

            float largestDistSqr = 0.0f;
            uint32_t largestAxis = 0;
            for (uint32_t k = 0; k < 3; ++k)
            {
                const float3 delta = points[maxIndex[k]] - points[minIndex[k]];
                const float distSqr = glm::dot(delta, delta);
                if (distSqr > largestDistSqr)
                {
                    largestDistSqr = distSqr;
                    largestAxis = k;
                }
            }

            float3 center = 0.5f * (points[minIndex[largestAxis]] + points[maxIndex[largestAxis]]);
            float radius = 0.5f * std::sqrt(largestDistSqr);
            float radiusSqr = radius * radius;

            for (const float3& p : points)
            {
                const float3 delta = p - center;
                const float distSqr = glm::dot(delta, delta);
                if (distSqr > radiusSqr)
                {
                    const float dist = std::sqrt(distSqr);
                    const float t = 0.5f + 0.5f * (radius / dist);
                    center = glm::mix(p, center, t);
                    radius = 0.5f * (radius + dist);
                    radiusSqr = radius * radius;
                }
            }

            return Spheref(center, radius);
        }

        struct SimplifyAttributeLayout
        {
            static constexpr size_t kAbsent = std::numeric_limits<size_t>::max();

            size_t normal = kAbsent;
            size_t tangent = kAbsent;
            size_t color = kAbsent;
            std::array<size_t, vg::kMaxTexCoordCount> texCoords{};

            size_t getAttributeFloatCount() const noexcept
            {
                size_t count = 0;

                if (normal != kAbsent)
                    count += 3;
                if (tangent != kAbsent)
                    count += 4;
                if (color != kAbsent)
                    count += 4;
                for (size_t texCoord : texCoords)
                {
                    if (texCoord != kAbsent)
                        count += 2;
                }

                return count;
            }
            uint32_t retryCount = 0;
        };

        SimplifyAttributeLayout makeSimplifyAttributeLayout(const MeshletVertexData& vertices)
        {
            SimplifyAttributeLayout layout;
            layout.texCoords.fill(SimplifyAttributeLayout::kAbsent);
            size_t count = 0;
            if (!vertices.normals.empty())
            {
                layout.normal = count;
                count += 3;
            }
            if (!vertices.tangents.empty())
            {
                layout.tangent = count;
                count += 4;
            }
            if (!vertices.colors.empty())
            {
                layout.color = count;
                count += 4;
            }
            for (uint32_t texCoordIndex = 0; texCoordIndex < vg::kMaxTexCoordCount; ++texCoordIndex)
            {
                if (!vertices.texCoords[texCoordIndex].empty())
                {
                    layout.texCoords[texCoordIndex] = count;
                    count += 2;
                }
            }
            return layout;
        }

        // 一批三角形用到的顶点被压缩成从 0 开始的新编号, sourceVertexIds 记录新编号对应的原顶点。
        struct TriangleBatch
        {
            std::vector<uint32_t> sourceVertexIds;
            std::vector<float3> positions;
            std::vector<float> attributes;
            std::vector<uint32_t> materialSlots;
            std::vector<uint32_t> indices;
            uint32_t retryCount = 0;
        };

        TriangleBatch buildTriangleBatch(
            std::span<const uint32_t> dagIndices, const MeshletVertexData& vertices, const SimplifyAttributeLayout& layout, bool withAttributes)
        {
            TriangleBatch batch;
            batch.sourceVertexIds.assign(dagIndices.begin(), dagIndices.end());
            std::sort(batch.sourceVertexIds.begin(), batch.sourceVertexIds.end());
            batch.sourceVertexIds.erase(std::unique(batch.sourceVertexIds.begin(), batch.sourceVertexIds.end()), batch.sourceVertexIds.end());

            const size_t vertexCount = batch.sourceVertexIds.size();
            batch.positions.resize(vertexCount);
            batch.materialSlots.resize(vertexCount);
            for (size_t i = 0; i < vertexCount; ++i)
            {
                batch.positions[i] = vertices.positions[batch.sourceVertexIds[i]];
                batch.materialSlots[i] = vertices.materialSlots[batch.sourceVertexIds[i]];
            }

            const size_t attributeCount = layout.getAttributeFloatCount();
            if (withAttributes && attributeCount > 0)
            {
                batch.attributes.resize(vertexCount * attributeCount);
                for (size_t i = 0; i < vertexCount; ++i)
                {
                    const uint32_t sourceVertex = batch.sourceVertexIds[i];
                    float* vertexAttributes = &batch.attributes[i * attributeCount];
                    if (layout.normal != SimplifyAttributeLayout::kAbsent)
                        std::memcpy(vertexAttributes + layout.normal, &vertices.normals[sourceVertex], sizeof(float3));
                    if (layout.tangent != SimplifyAttributeLayout::kAbsent)
                        std::memcpy(vertexAttributes + layout.tangent, &vertices.tangents[sourceVertex], sizeof(float4));
                    if (layout.color != SimplifyAttributeLayout::kAbsent)
                        std::memcpy(vertexAttributes + layout.color, &vertices.colors[sourceVertex], sizeof(float4));
                    for (uint32_t texCoordIndex = 0; texCoordIndex < vg::kMaxTexCoordCount; ++texCoordIndex)
                    {
                        if (layout.texCoords[texCoordIndex] != SimplifyAttributeLayout::kAbsent)
                            std::memcpy(vertexAttributes + layout.texCoords[texCoordIndex], &vertices.texCoords[texCoordIndex][sourceVertex], sizeof(float2));
                    }
                }
            }

            batch.indices.resize(dagIndices.size());
            for (size_t i = 0; i < dagIndices.size(); ++i)
            {
                auto it = std::lower_bound(batch.sourceVertexIds.begin(), batch.sourceVertexIds.end(), dagIndices[i]);
                batch.indices[i] = static_cast<uint32_t>(it - batch.sourceVertexIds.begin());
            }
            return batch;
        }

        void logUvWinding(uint32_t level, std::span<const Meshlet> meshlets,
            const MeshletVertexData& vertices)
        {
            if (vertices.texCoords[0].empty())
            {
                LOG_INFO("[MeshletDAG] level {} UV0 winding: no UV0", level);
                return;
            }

            size_t positive = 0;
            size_t negative = 0;
            size_t zero = 0;
            size_t nonFinite = 0;
            size_t skippedPositions = 0;
            const bool countMixedPositions = meshlets.size() <= kMaxGroupSize;
            std::vector<std::tuple<float, float, float, uint8_t>> positions;
            for (const Meshlet& meshlet : meshlets)
            {
                const std::vector<uint8_t>& indices = meshlet.triangleIndices;
                for (size_t i = 0; i < indices.size(); i += 3)
                {
                    const float2& a = vertices.texCoords[0][meshlet.vertexIds[indices[i]]];
                    const float2& b = vertices.texCoords[0][meshlet.vertexIds[indices[i + 1]]];
                    const float2& c = vertices.texCoords[0][meshlet.vertexIds[indices[i + 2]]];
                    const float determinant = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                    const uint8_t winding = determinant < 0.0f ? 1 : (determinant > 0.0f ? 2 : 0);
                    if (!std::isfinite(determinant))
                        ++nonFinite;
                    else if (winding == 1)
                        ++negative;
                    else if (winding == 2)
                        ++positive;
                    else
                        ++zero;

                    if (countMixedPositions && winding != 0 && std::isfinite(determinant))
                    {
                        for (size_t corner = 0; corner < 3; ++corner)
                        {
                            const float3& p = vertices.positions[meshlet.vertexIds[indices[i + corner]]];
                            if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z))
                                positions.emplace_back(p.x, p.y, p.z, winding);
                            else
                                ++skippedPositions;
                        }
                    }
                }
            }
            LOG_INFO("[MeshletDAG] level {} UV0 winding: positive {}, negative {}, zero {}, non-finite {}",
                level, positive, negative, zero, nonFinite);
            if (countMixedPositions)
            {
                std::sort(positions.begin(), positions.end());
                size_t mixed = 0;
                for (size_t first = 0; first < positions.size();)
                {
                    size_t last = first;
                    uint8_t winding = 0;
                    while (last < positions.size()
                        && std::get<0>(positions[last]) == std::get<0>(positions[first])
                        && std::get<1>(positions[last]) == std::get<1>(positions[first])
                        && std::get<2>(positions[last]) == std::get<2>(positions[first]))
                    {
                        winding |= std::get<3>(positions[last]);
                        ++last;
                    }
                    mixed += winding == 3;
                    first = last;
                }
                LOG_INFO("[MeshletDAG] level {} UV0 winding: mixed exact positions {}, non-finite position corners skipped {}",
                    level, mixed, skippedPositions);
            }
        }

        void assignPositionIds(MeshletVertexData& vertices)
        {
            const size_t vertexCount = vertices.positions.size();
            auto positionLess = [&vertices](uint32_t a, uint32_t b)
            {
                const float3& pa = vertices.positions[a];
                const float3& pb = vertices.positions[b];
                return std::tie(pa.x, pa.y, pa.z) < std::tie(pb.x, pb.y, pb.z);
                uint32_t retryCount = 0;
        };

            std::vector<uint32_t> sortedVertices(vertexCount);
            std::iota(sortedVertices.begin(), sortedVertices.end(), 0u);
            std::sort(std::execution::par, sortedVertices.begin(), sortedVertices.end(), positionLess);

            vertices.positionIds.resize(vertexCount);
            for (size_t i = 0; i < vertexCount; ++i)
            {
                const bool samePosition = i > 0 && !positionLess(sortedVertices[i - 1], sortedVertices[i]);
                vertices.positionIds[sortedVertices[i]] = samePosition ? vertices.positionIds[sortedVertices[i - 1]] : sortedVertices[i];
            }
        }

        std::vector<Meshlet> buildMeshletBatch(
            std::span<const uint32_t> indices,
            std::span<const float3> positions,
            std::span<const uint32_t> materialSlots,
            std::span<const uint32_t> outputVertexIds,
            uint32_t level,
            bool skipVertexCacheOptimize)
        {
            std::vector<uint32_t> optimizedIndices;
            std::span<const uint32_t> sourceIndices = indices;
            if (!skipVertexCacheOptimize)
            {
                optimizedIndices.resize(indices.size());
                meshopt_optimizeVertexCache(optimizedIndices.data(), indices.data(), indices.size(), positions.size());
                sourceIndices = optimizedIndices;
            }

            const size_t maxMeshlets = meshopt_buildMeshletsBound(
                sourceIndices.size(),
                kMaxMeshletVertices,
                level == 0 ? kMinMeshletTriangles : kMaxMeshletTriangles);
            std::vector<meshopt_Meshlet> meshlets(maxMeshlets);
            std::vector<uint32_t> meshletVertices(sourceIndices.size());
            std::vector<uint8_t> meshletTriangles(sourceIndices.size());

            const size_t meshletCount = (level == 0)
                ? meshopt_buildMeshletsFlex(
                    meshlets.data(), meshletVertices.data(), meshletTriangles.data(),
                    sourceIndices.data(), sourceIndices.size(),
                    &positions[0].x, positions.size(), sizeof(float3),
                    kMaxMeshletVertices, kMinMeshletTriangles, kMaxMeshletTriangles, kConeWeight, kSplitFactor)
                : meshopt_buildMeshlets(
                    meshlets.data(), meshletVertices.data(), meshletTriangles.data(),
                    sourceIndices.data(), sourceIndices.size(),
                    &positions[0].x, positions.size(), sizeof(float3),
                    kMaxMeshletVertices, kMaxMeshletTriangles, 0.0f);
            meshlets.resize(meshletCount);

            std::vector<Meshlet> batch;
            batch.reserve(meshletCount);

            for (const meshopt_Meshlet& sourceMeshlet : meshlets)
            {
                Meshlet meshlet;
                meshlet.level = level;
                meshlet.vertexIds.resize(sourceMeshlet.vertex_count);
                for (uint32_t v = 0; v < sourceMeshlet.vertex_count; ++v)
                    meshlet.vertexIds[v] = outputVertexIds[meshletVertices[sourceMeshlet.vertex_offset + v]];

                const uint32_t triangleCount = sourceMeshlet.triangle_count;
                const uint8_t* sourceTriangles = &meshletTriangles[sourceMeshlet.triangle_offset];
                auto slotOfMeshletVertex = [&](uint8_t meshletVertex)
                {
                    return materialSlots[meshletVertices[sourceMeshlet.vertex_offset + meshletVertex]];
                    uint32_t retryCount = 0;
        };

                std::vector<uint32_t> triangleSlots(triangleCount);
                std::vector<std::pair<uint32_t, uint32_t>> slotCounts;
                for (uint32_t tri = 0; tri < triangleCount; ++tri)
                {
                    const uint32_t slot = slotOfMeshletVertex(sourceTriangles[tri * 3]);
                    triangleSlots[tri] = slot;
                    auto it = std::find_if(slotCounts.begin(), slotCounts.end(), [slot](const auto& entry) { return entry.first == slot; });
                    if (it == slotCounts.end())
                        slotCounts.emplace_back(slot, 1u);
                    else
                        ++it->second;
                }
                auto slotCount = [&slotCounts](uint32_t slot)
                {
                    return std::find_if(slotCounts.begin(), slotCounts.end(), [slot](const auto& entry) { return entry.first == slot; })->second;
                    uint32_t retryCount = 0;
        };

                std::vector<uint32_t> triangleOrder(triangleCount);
                std::iota(triangleOrder.begin(), triangleOrder.end(), 0u);
                std::sort(triangleOrder.begin(), triangleOrder.end(), [&](uint32_t a, uint32_t b)
                {
                    const uint32_t countA = slotCount(triangleSlots[a]);
                    const uint32_t countB = slotCount(triangleSlots[b]);
                    if (countA != countB)
                        return countA > countB;
                    if (triangleSlots[a] != triangleSlots[b])
                        return triangleSlots[a] < triangleSlots[b];
                    return a < b;
                });

                meshlet.triangleIndices.resize(triangleCount * 3);
                for (uint32_t sortedTri = 0; sortedTri < triangleCount; ++sortedTri)
                {
                    const uint32_t tri = triangleOrder[sortedTri];
                    for (uint32_t corner = 0; corner < 3; ++corner)
                    {
                        const uint8_t local = sourceTriangles[tri * 3 + corner];
                        meshlet.triangleIndices[sortedTri * 3 + corner] = local;
                    }

                    const uint32_t slot = triangleSlots[tri];
                    if (meshlet.materialRanges.empty() || meshlet.materialRanges.back().materialSlot != slot)
                        meshlet.materialRanges.push_back({ static_cast<uint8_t>(sortedTri), 1u, slot });
                    else
                        ++meshlet.materialRanges.back().triangleCount;
                }

                std::vector<float3> points(meshlet.vertexIds.size());
                for (size_t v = 0; v < points.size(); ++v)
                    points[v] = positions[meshletVertices[sourceMeshlet.vertex_offset + v]];
                meshlet.sphereBounds = computeBoundingSphere(points);

                batch.push_back(std::move(meshlet));
            }
            return batch;
        }

        std::vector<uint32_t> getMeshletIndices(const Meshlet& meshlet)
        {
            std::vector<uint32_t> indices(meshlet.triangleIndices.size());
            for (size_t i = 0; i < indices.size(); ++i)
                indices[i] = meshlet.vertexIds[meshlet.triangleIndices[i]];
            return indices;
        }

        void assignLeafExternalEdges(MeshletDAG& dag)
        {
            std::vector<uint32_t> indices;
            std::vector<uint32_t> owner;
            for (uint32_t meshletIndex = 0; meshletIndex < dag.meshlets.size(); ++meshletIndex)
            {
                const Meshlet& meshlet = dag.meshlets[meshletIndex];
                for (uint8_t local : meshlet.triangleIndices)
                {
                    indices.push_back(meshlet.vertexIds[local]);
                    owner.push_back(meshletIndex);
                }
            }
            Adjacency adjacency(dag.vertices.positions, indices);
            size_t offset = 0;
            for (uint32_t meshletIndex = 0; meshletIndex < dag.meshlets.size(); ++meshletIndex)
            {
                Meshlet& meshlet = dag.meshlets[meshletIndex];
                meshlet.externalEdges.resize(meshlet.triangleIndices.size());
                for (size_t corner = 0; corner < meshlet.triangleIndices.size(); ++corner)
                {
                    size_t externalCount = 0;
                    for (uint32_t adjacentCorner : adjacency.adjacent(static_cast<uint32_t>(offset + corner)))
                        externalCount += owner[adjacentCorner] != meshletIndex;
                    meshlet.externalEdges[corner] = static_cast<uint8_t>(std::min<size_t>(externalCount, UINT8_MAX));
                }
                offset += meshlet.triangleIndices.size();
            }
        }

        struct GroupSimplifyResult
        {
            std::vector<Meshlet> meshlets;
            MeshletVertexData newVertices;
            Spheref lodBounds{ float3(0.0f), 0.0f };
            float parentLodError = 0.0f;
            uint32_t retryCount = 0;
        };

        struct MergedCluster
        {
            TriangleBatch triangles;
            SimplifyAttributeLayout layout;
            std::vector<uint32_t> materialSlots;
            std::vector<uint8_t> externalEdges;
            float surfaceArea = 0.0f;
            bool hasTangents = false;
            bool hasColors = false;
            uint32_t texCoordCount = 0;
            uint32_t retryCount = 0;
        };

        [[maybe_unused]] MergedCluster mergeGroupMeshlets(const MeshletDAG& dag,
            std::span<const uint32_t> members, uint32_t levelFirstMeshlet)
        {
            MergedCluster merged;
            merged.layout = makeSimplifyAttributeLayout(dag.vertices);
            merged.hasTangents = merged.layout.tangent != SimplifyAttributeLayout::kAbsent;
            merged.hasColors = merged.layout.color != SimplifyAttributeLayout::kAbsent;
            for (size_t offset : merged.layout.texCoords)
                merged.texCoordCount += offset != SimplifyAttributeLayout::kAbsent;

            std::vector<uint32_t> indices;
            std::vector<uint32_t> owners;
            for (uint32_t member : members)
            {
                const Meshlet& meshlet = dag.meshlets[levelFirstMeshlet + member];
                assert(meshlet.externalEdges.size() == meshlet.triangleIndices.size());
                for (size_t corner = 0; corner < meshlet.triangleIndices.size(); ++corner)
                {
                    indices.push_back(meshlet.vertexIds[meshlet.triangleIndices[corner]]);
                    owners.push_back(member);
                    merged.externalEdges.push_back(meshlet.externalEdges[corner]);
                }
                for (uint32_t triangle = 0; triangle < meshlet.getTriangleCount(); ++triangle)
                {
                    const auto range = std::find_if(meshlet.materialRanges.begin(), meshlet.materialRanges.end(),
                        [triangle](const MeshletMaterialRange& r)
                        { return triangle >= r.triangleStart && triangle < uint32_t(r.triangleStart) + r.triangleCount; });
                    assert(range != meshlet.materialRanges.end());
                    merged.materialSlots.push_back(range->materialSlot);
                }
            }
            Adjacency adjacency(dag.vertices.positions, indices);
            for (uint32_t corner = 0; corner < indices.size(); ++corner)
            {
                uint32_t internal = 0;
                for (uint32_t adjacent : adjacency.adjacent(corner))
                    internal += owners[corner] != owners[adjacent];
                merged.externalEdges[corner] = static_cast<uint8_t>(
                    internal >= merged.externalEdges[corner] ? 0 : merged.externalEdges[corner] - internal);
            }
            for (size_t i = 0; i < indices.size(); i += 3)
            {
                const float3& a = dag.vertices.positions[indices[i]];
                const float3& b = dag.vertices.positions[indices[i + 1]];
                const float3& c = dag.vertices.positions[indices[i + 2]];
                merged.surfaceArea += 0.5f * glm::length(glm::cross(b - a, c - a));
            }
            merged.triangles = buildTriangleBatch(indices, dag.vertices, merged.layout, true);
            return merged;
        }

        using PositionEdge = std::tuple<float, float, float, float, float, float>;

        struct PositionEdgeHash
        {
            size_t operator()(const PositionEdge& edge) const noexcept
            {
                return EdgeHash::hash(
                    float3(std::get<0>(edge), std::get<1>(edge), std::get<2>(edge)),
                    float3(std::get<3>(edge), std::get<4>(edge), std::get<5>(edge))
                );
            }
        };

        PositionEdge positionEdge(const float3& a, const float3& b)
        {
            return {a.x, a.y, a.z, b.x, b.y, b.z};
        }

        struct PositionEdgeTable
        {
            struct Entry
            {
                PositionEdge edge;
                uint8_t value = 0;
            };

            HashTable table;
            std::vector<Entry> entries;

            void reset(size_t maxItems)
            {
                size_t buckets = 1;
                while (buckets < maxItems * 2)
                    buckets <<= 1;
                table.clear(buckets, maxItems);
                entries.clear();
                if (entries.capacity() < maxItems)
                    entries.reserve(maxItems);
            }

            void insertMax(const PositionEdge& edge, uint8_t value)
            {
                const size_t hash = PositionEdgeHash{}(edge);
                for (uint32_t i = table.first(hash); i != HashTable::invalid; i = table.next(i))
                {
                    if (entries[i].edge == edge)
                    {
                        entries[i].value = std::max(entries[i].value, value);
                        return;
                    }
                }
                const uint32_t index = static_cast<uint32_t>(entries.size());
                entries.push_back(Entry{ edge, value });
                table.add(hash, index);
            }

            uint8_t find(const PositionEdge& edge) const
            {
                const size_t hash = PositionEdgeHash{}(edge);
                for (uint32_t i = table.first(hash); i != HashTable::invalid; i = table.next(i))
                {
                    if (entries[i].edge == edge)
                        return entries[i].value;
                }
                return 0;
            }
        };

        void correctSimplifiedNormal(float* attributes)
        {
            float3 normal(attributes[0], attributes[1], attributes[2]);
            float length = glm::length(normal);
            normal = length > 1e-8f ? normal / length : float3(0.0f, 0.0f, 1.0f);
            attributes[0] = normal.x; attributes[1] = normal.y; attributes[2] = normal.z;
        }

        void correctSimplifiedNormalAndTangent(float* attributes)
        {
            correctSimplifiedNormal(attributes);
            const float3 normal(attributes[0], attributes[1], attributes[2]);
            float3 tangent(attributes[3], attributes[4], attributes[5]);
            tangent -= normal * glm::dot(normal, tangent);
            float length = glm::length(tangent);
            if (length <= 1e-8f)
            {
                float3 axis = std::abs(normal.x) < 0.9f ? float3(1.0f, 0.0f, 0.0f) : float3(0.0f, 1.0f, 0.0f);
                tangent = glm::cross(normal, axis);
                length = glm::length(tangent);
            }
            tangent /= length;
            attributes[3] = tangent.x; attributes[4] = tangent.y; attributes[5] = tangent.z;
        }

        [[maybe_unused]] float simplifyMergedCluster(MergedCluster& cluster, uint32_t targetNumTris,
            float targetError, uint32_t limitNumTris)
        {
            TriangleBatch& batch = cluster.triangles;
            const size_t triangleCount = batch.indices.size() / 3;
            if (triangleCount == 0 || limitNumTris >= triangleCount || (targetNumTris >= triangleCount && targetError == 0.0f))
                return 0.0f;
            assert(cluster.externalEdges.size() == batch.indices.size());
            assert(cluster.materialSlots.size() == triangleCount);
            const size_t attributeCount = cluster.layout.getAttributeFloatCount();
            const size_t stride = 3 + attributeCount;
            std::vector<float> packed(batch.positions.size() * stride);
            const float inputArea = cluster.surfaceArea;
            float triangleSize = std::sqrt(std::max(0.0f, inputArea) / static_cast<float>(triangleCount));
            if (!std::isfinite(triangleSize)) triangleSize = 0.0f;
            const int exponent = std::clamp(-2 - std::ilogb(std::max(triangleSize, 0.00002f)), -126, 127);
            const float scale = std::ldexp(1.0f, exponent);
            for (size_t v = 0; v < batch.positions.size(); ++v)
            {
                float3 p = batch.positions[v] * scale;
                packed[v * stride] = p.x; packed[v * stride + 1] = p.y; packed[v * stride + 2] = p.z;
                if (attributeCount)
                    std::copy_n(batch.attributes.data() + v * attributeCount, attributeCount, packed.data() + v * stride + 3);
            }
            std::array<double, vg::kMaxTexCoordCount> uvArea{};
            std::vector<int32_t> materials(triangleCount);
            for (size_t tri = 0; tri < triangleCount; ++tri)
            {
                uint32_t bits = cluster.materialSlots[tri] & 0x00ffffffu;
                for (uint32_t uv = 0; uv < vg::kMaxTexCoordCount; ++uv)
                {
                    size_t offset = cluster.layout.texCoords[uv];
                    if (offset == SimplifyAttributeLayout::kAbsent) continue;
                    assert(uv < 8);
                    const float* a = batch.attributes.data() + batch.indices[tri * 3] * attributeCount + offset;
                    const float* b = batch.attributes.data() + batch.indices[tri * 3 + 1] * attributeCount + offset;
                    const float* c = batch.attributes.data() + batch.indices[tri * 3 + 2] * attributeCount + offset;
                    float signedArea = 0.5f * ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]));
                    uvArea[uv] += std::abs(signedArea);
                    if (signedArea >= 0.0f && uv < 8) bits |= uint32_t(1) << (uv + 24);
                }
                materials[tri] = static_cast<int32_t>(bits);
            }
            std::vector<float> weights(attributeCount, 0.0f);
            if (cluster.layout.normal != SimplifyAttributeLayout::kAbsent)
                std::fill_n(weights.begin() + cluster.layout.normal, 3, 1.0f);
            if (cluster.hasTangents)
            {
                std::fill_n(weights.begin() + cluster.layout.tangent, 3, 0.0625f);
                weights[cluster.layout.tangent + 3] = 0.5f;
            }
            if (cluster.hasColors) std::fill_n(weights.begin() + cluster.layout.color, 4, 0.0625f);
            for (uint32_t uv = 0; uv < vg::kMaxTexCoordCount; ++uv)
            {
                size_t offset = cluster.layout.texCoords[uv];
                if (offset == SimplifyAttributeLayout::kAbsent) continue;
                float uvSize = static_cast<float>(std::sqrt(uvArea[uv] / triangleCount));
                if (!std::isfinite(uvSize)) uvSize = 0.0f;
                std::fill_n(weights.begin() + offset, 2, 1.0f / (128.0f * std::max(uvSize, 1e-4f)));
            }
            size_t externalCornerCount = 0;
            for (uint8_t e : cluster.externalEdges)
                externalCornerCount += (e != 0);
            thread_local PositionEdgeTable lockedEdges;
            lockedEdges.reset(std::max<size_t>(externalCornerCount, 1));
            MeshSimplifier simplifier(packed.data(), static_cast<uint32_t>(batch.positions.size()), batch.indices.data(),
                static_cast<uint32_t>(batch.indices.size()), materials.data(), static_cast<uint32_t>(attributeCount));
            auto packedPosition = [&](uint32_t v) { const float* p = packed.data() + size_t(v) * stride; return float3(p[0], p[1], p[2]); };
            for (size_t corner = 0; corner < batch.indices.size(); ++corner)
            {
                if (!cluster.externalEdges[corner]) continue;
                size_t next = corner - corner % 3 + (corner + 1) % 3;
                float3 a = packedPosition(batch.indices[corner]), b = packedPosition(batch.indices[next]);
                simplifier.lockPosition(a); simplifier.lockPosition(b);
                lockedEdges.insertMax(positionEdge(a, b), cluster.externalEdges[corner]);
            }
            simplifier.setAttributeWeights(weights.data());
            simplifier.setEdgeWeight(2.0f);
            if (cluster.layout.normal == 0)
                simplifier.setCorrectAttributes(cluster.hasTangents ? correctSimplifiedNormalAndTangent : correctSimplifiedNormal);
            float scaledError = targetError * scale;
            float maxError = simplifier.simplify(static_cast<uint32_t>(batch.positions.size()), targetNumTris,
                scaledError * scaledError, 0, limitNumTris, std::numeric_limits<float>::max());
            simplifier.compact();
            const size_t vertexCount = simplifier.getRemainingVertexCount();
            batch.indices.resize(size_t(simplifier.getRemainingTriangleCount()) * 3);
            materials.resize(batch.indices.size() / 3);

            const std::span<const uint32_t> compactedSources = simplifier.getCompactedSourceVertices();
            const std::vector<uint32_t> oldSources = std::move(batch.sourceVertexIds);
            batch.positions.resize(vertexCount); batch.attributes.resize(vertexCount * attributeCount);
            batch.sourceVertexIds.resize(vertexCount); batch.materialSlots.assign(vertexCount, 0);
            for (size_t v = 0; v < vertexCount; ++v)
            {
                batch.positions[v] = packedPosition(static_cast<uint32_t>(v)) / scale;
                if (attributeCount) std::copy_n(packed.data() + v * stride + 3, attributeCount, batch.attributes.data() + v * attributeCount);
                batch.sourceVertexIds[v] = oldSources[compactedSources[v]];
            }
            cluster.externalEdges.assign(batch.indices.size(), 0);
            cluster.materialSlots.resize(materials.size());
            cluster.surfaceArea = 0.0f;
            for (size_t tri = 0; tri < materials.size(); ++tri)
            {
                uint32_t material = static_cast<uint32_t>(materials[tri]) & 0x00ffffffu;
                cluster.materialSlots[tri] = material;
                for (size_t k = 0; k < 3; ++k)
                {
                    size_t corner = tri * 3 + k, next = tri * 3 + (k + 1) % 3;
                    batch.materialSlots[batch.indices[corner]] = material;
                    const uint8_t edgeCount = lockedEdges.find(positionEdge(packedPosition(batch.indices[corner]), packedPosition(batch.indices[next])));
                    if (edgeCount != 0) cluster.externalEdges[corner] = edgeCount;
                }
                float3 a = batch.positions[batch.indices[tri * 3]], b = batch.positions[batch.indices[tri * 3 + 1]], c = batch.positions[batch.indices[tri * 3 + 2]];
                cluster.surfaceArea += 0.5f * glm::length(glm::cross(b - a, c - a));
            }
            const float simplifyError = std::sqrt(std::max(0.0f, maxError)) / scale;
            return simplifyError;
        }

        [[maybe_unused]] void splitSimplifiedCluster(const MergedCluster& cluster, uint32_t level,
            std::vector<Meshlet>& outMeshlets, std::vector<uint32_t>& outVertexRemap)
        {
            const TriangleBatch& batch = cluster.triangles;
            outVertexRemap.resize(batch.positions.size());
            std::iota(outVertexRemap.begin(), outVertexRemap.end(), 0u);
            if (batch.indices.empty()) { outMeshlets.clear(); return; }
            outMeshlets = buildMeshletBatch(batch.indices, batch.positions, batch.materialSlots, outVertexRemap, level, false);

            size_t externalCornerCount = 0;
            for (uint8_t e : cluster.externalEdges)
                externalCornerCount += (e != 0);
            thread_local PositionEdgeTable external;
            external.reset(std::max<size_t>(externalCornerCount, 1));
            for (size_t corner = 0; corner < batch.indices.size(); ++corner)
            {
                if (!cluster.externalEdges[corner]) continue;
                size_t next = corner - corner % 3 + (corner + 1) % 3;
                external.insertMax(positionEdge(batch.positions[batch.indices[corner]], batch.positions[batch.indices[next]]), cluster.externalEdges[corner]);
            }
            thread_local std::vector<uint32_t> splitIndices;
            thread_local std::vector<uint32_t> owners;
            splitIndices.clear();
            owners.clear();
            for (uint32_t meshletIndex = 0; meshletIndex < outMeshlets.size(); ++meshletIndex)
            {
                const Meshlet& meshlet = outMeshlets[meshletIndex];
                for (uint8_t local : meshlet.triangleIndices)
                {
                    splitIndices.push_back(meshlet.vertexIds[local]);
                    owners.push_back(meshletIndex);
                }
            }
            Adjacency adjacency(batch.positions, splitIndices);
            size_t offset = 0;
            for (uint32_t meshletIndex = 0; meshletIndex < outMeshlets.size(); ++meshletIndex)
            {
                Meshlet& meshlet = outMeshlets[meshletIndex];
                meshlet.externalEdges.assign(meshlet.triangleIndices.size(), 0);
                for (size_t corner = 0; corner < meshlet.triangleIndices.size(); ++corner)
                {
                    size_t global = offset + corner;
                    size_t next = global - global % 3 + (global + 1) % 3;
                    size_t count = external.find(positionEdge(batch.positions[splitIndices[global]], batch.positions[splitIndices[next]]));
                    for (uint32_t adjacent : adjacency.adjacent(static_cast<uint32_t>(global)))
                        count += owners[adjacent] != meshletIndex;
                    meshlet.externalEdges[corner] = static_cast<uint8_t>(std::min<size_t>(count, UINT8_MAX));
                }
                offset += meshlet.triangleIndices.size();
            }
        }

        float3 normalizeOr(const float3& value, const float3& fallback)
        {
            const float length = glm::length(value);
            return length > 1e-8f ? value / length : fallback;
        }

        void appendSimplifiedVertex(
            MeshletVertexData& destination, const TriangleBatch& triangles, uint32_t compactedVertex,
            const MeshletVertexData& vertices, const SimplifyAttributeLayout& layout)
        {
            const uint32_t sourceVertex = triangles.sourceVertexIds[compactedVertex];
            const float* attributes = triangles.attributes.empty() ? nullptr : &triangles.attributes[compactedVertex * layout.getAttributeFloatCount()];

            destination.positions.push_back(triangles.positions[compactedVertex]);
            destination.materialSlots.push_back(triangles.materialSlots[compactedVertex]);
            destination.positionIds.push_back(vertices.positionIds[sourceVertex]);
            if (layout.normal != SimplifyAttributeLayout::kAbsent)
            {
                const float3 normal(attributes[layout.normal], attributes[layout.normal + 1], attributes[layout.normal + 2]);
                destination.normals.push_back(normalizeOr(normal, vertices.normals[sourceVertex]));
            }
            if (layout.tangent != SimplifyAttributeLayout::kAbsent)
            {
                const float4& sourceTangent = vertices.tangents[sourceVertex];
                float3 tangent(attributes[layout.tangent], attributes[layout.tangent + 1], attributes[layout.tangent + 2]);
                float3 fallback(sourceTangent);
                if (layout.normal != SimplifyAttributeLayout::kAbsent)
                {
                    const float3 normal = destination.normals.back();
                    tangent -= normal * glm::dot(normal, tangent);
                    fallback -= normal * glm::dot(normal, fallback);
                    if (glm::dot(fallback, fallback) <= 1e-16f)
                    {
                        const float3 axis = std::abs(normal.x) < 0.9f ? float3(1.0f, 0.0f, 0.0f) : float3(0.0f, 1.0f, 0.0f);
                        fallback = glm::cross(normal, axis);
                    }
                }
                const float sign = attributes[layout.tangent + 3];
                destination.tangents.push_back(float4(
                    normalizeOr(tangent, normalizeOr(fallback, float3(1.0f, 0.0f, 0.0f))),
                    sign > 0.0f ? 1.0f : (sign < 0.0f ? -1.0f : sourceTangent.w)
                ));
            }
            if (layout.color != SimplifyAttributeLayout::kAbsent)
            {
                destination.colors.push_back(glm::clamp(
                    float4(attributes[layout.color], attributes[layout.color + 1], attributes[layout.color + 2], attributes[layout.color + 3]),
                    float4(0.0f), float4(1.0f)
                ));
            }
            for (uint32_t texCoordIndex = 0; texCoordIndex < vg::kMaxTexCoordCount; ++texCoordIndex)
            {
                if (layout.texCoords[texCoordIndex] != SimplifyAttributeLayout::kAbsent)
                    destination.texCoords[texCoordIndex].push_back(float2(attributes[layout.texCoords[texCoordIndex]], attributes[layout.texCoords[texCoordIndex] + 1]));
            }
        }

        void appendVertices(MeshletVertexData& destination, const MeshletVertexData& source)
        {
            auto append = [](auto& to, const auto& from) { to.insert(to.end(), from.begin(), from.end()); };
            append(destination.positions, source.positions);
            append(destination.normals, source.normals);
            append(destination.tangents, source.tangents);
            append(destination.colors, source.colors);
            for (uint32_t texCoordIndex = 0; texCoordIndex < vg::kMaxTexCoordCount; ++texCoordIndex)
                append(destination.texCoords[texCoordIndex], source.texCoords[texCoordIndex]);
            append(destination.materialSlots, source.materialSlots);
            append(destination.positionIds, source.positionIds);
        }

        template <typename T>
        std::vector<T> gatherStream(std::span<const T> source, const std::vector<uint32_t>& sourceOfVertex)
        {
            std::vector<T> result;
            if (source.empty())
                return result;
            result.resize(sourceOfVertex.size());
            for (size_t i = 0; i < sourceOfVertex.size(); ++i)
                result[i] = source[sourceOfVertex[i]];
            return result;
        }

        bool isUvMirrored(const MeshletBuildInput& input, size_t triangle)
        {
            const std::span<const float2> texCoords = input.texCoords[0];
            if (texCoords.empty())
                return false;
            const float2& a = texCoords[input.indices[triangle * 3]];
            const float2& b = texCoords[input.indices[triangle * 3 + 1]];
            const float2& c = texCoords[input.indices[triangle * 3 + 2]];
            return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) < 0.0f;
        }

        MeshletVertexData splitVerticesAtSeams(const MeshletBuildInput& input, std::vector<uint32_t>& splitIndices)
        {
            constexpr uint32_t kUnassignedRegion = ~0u;
            const size_t sourceVertexCount = input.positions.size();
            const size_t triangleCount = input.indices.size() / 3;
            assert(input.triangleMaterialSlots.empty() || input.triangleMaterialSlots.size() == triangleCount);

            std::vector<uint32_t> vertexRegion(sourceVertexCount, kUnassignedRegion);
            std::vector<uint32_t> sourceOfVertex(sourceVertexCount);
            std::iota(sourceOfVertex.begin(), sourceOfVertex.end(), 0u);
            std::vector<uint32_t> slots(sourceVertexCount, 0u);
            std::unordered_map<uint64_t, uint32_t> copies;
            std::vector<uint32_t> expandedIndices(input.indices.size());

            for (size_t tri = 0; tri < triangleCount; ++tri)
            {
                const uint32_t slot = input.triangleMaterialSlots.empty() ? 0u : input.triangleMaterialSlots[tri];
                const uint32_t region = (slot << 1) | (isUvMirrored(input, tri) ? 1u : 0u);
                for (size_t corner = 0; corner < 3; ++corner)
                {
                    const uint32_t vertex = input.indices[tri * 3 + corner];
                    uint32_t& assigned = vertexRegion[vertex];
                    if (assigned == kUnassignedRegion)
                    {
                        assigned = region;
                        slots[vertex] = slot;
                        expandedIndices[tri * 3 + corner] = vertex;
                    }
                    else if (assigned == region)
                    {
                        expandedIndices[tri * 3 + corner] = vertex;
                    }
                    else
                    {
                        const uint64_t key = (static_cast<uint64_t>(vertex) << 32) | region;
                        auto [it, inserted] = copies.try_emplace(key, static_cast<uint32_t>(sourceOfVertex.size()));
                        if (inserted)
                        {
                            sourceOfVertex.push_back(vertex);
                            slots.push_back(slot);
                        }
                        expandedIndices[tri * 3 + corner] = it->second;
                    }
                }
            }

            MeshletVertexData expanded;
            expanded.positions = gatherStream<float3>(input.positions, sourceOfVertex);
            expanded.normals = gatherStream<float3>(input.normals, sourceOfVertex);
            expanded.tangents = gatherStream<float4>(input.tangents, sourceOfVertex);
            expanded.colors = gatherStream<float4>(input.colors, sourceOfVertex);
            for (uint32_t texCoordIndex = 0; texCoordIndex < vg::kMaxTexCoordCount; ++texCoordIndex)
                expanded.texCoords[texCoordIndex] = gatherStream<float2>(input.texCoords[texCoordIndex], sourceOfVertex);
            expanded.materialSlots = std::move(slots);

            splitIndices = std::move(expandedIndices);

            LOG_INFO(
                "[MeshletDAG] seam split: {} -> {} vertices ({} copies)",
                sourceVertexCount, expanded.positions.size(), sourceOfVertex.size() - sourceVertexCount
            );
            return expanded;
        }

        void partitionRootMeshlets(MeshletDAG& dag)
        {
            std::vector<uint32_t> rootMeshlets;
            for (uint32_t i = 0; i < dag.meshlets.size(); ++i)
            {
                if (dag.meshlets[i].group == kInvalidGroupIndex)
                    rootMeshlets.push_back(i);
            }

            std::vector<uint32_t> meshletIndexCounts(rootMeshlets.size());
            std::vector<uint32_t> meshletVertexIndices;
            for (size_t i = 0; i < rootMeshlets.size(); ++i)
            {
                std::vector<uint32_t> indices = getMeshletIndices(dag.meshlets[rootMeshlets[i]]);
                meshletIndexCounts[i] = static_cast<uint32_t>(indices.size());
                meshletVertexIndices.insert(meshletVertexIndices.end(), indices.begin(), indices.end());
            }

            std::vector<uint32_t> groupOfMeshlet(rootMeshlets.size());
            const size_t groupCount = meshopt_partitionClusters(
                groupOfMeshlet.data(), meshletVertexIndices.data(), meshletVertexIndices.size(),
                meshletIndexCounts.data(), rootMeshlets.size(),
                &dag.vertices.positions[0].x, dag.vertices.positions.size(), sizeof(float3),
                kTargetGroupSize
            );

            const uint32_t firstGroup = static_cast<uint32_t>(dag.groups.size());
            dag.groups.resize(firstGroup + groupCount);
            for (size_t i = 0; i < rootMeshlets.size(); ++i)
            {
                const uint32_t groupId = firstGroup + groupOfMeshlet[i];
                MeshletGroup& group = dag.groups[groupId];
                Meshlet& meshlet = dag.meshlets[rootMeshlets[i]];
                group.lodBounds += meshlet.lodBounds;
                group.level = meshlet.level;
                group.parentLodError = kRootParentLodError;
                group.meshlets.push_back(rootMeshlets[i]);
                meshlet.group = groupId;
            }
        }
    }

    MeshletDAG buildMeshletDAG(const MeshletBuildInput& input)
    {
        const auto start = std::chrono::steady_clock::now();
        LOG_INFO("[MeshletDAG] building: {} vertices, {} triangles", input.positions.size(), input.indices.size() / 3);

        std::vector<uint32_t> indices;
        MeshletDAG dag;
        dag.vertices = splitVerticesAtSeams(input, indices);
        dag.initialVertexCount = static_cast<uint32_t>(dag.vertices.positions.size());
        assignPositionIds(dag.vertices);
        assert(dag.initialVertexCount < kNewVertexFlag);
        const size_t triangleCount = indices.size() / 3;

        const SimplifyAttributeLayout attributeLayout = makeSimplifyAttributeLayout(dag.vertices);


        const size_t leafChunkCount = chooseLeafChunkCount(triangleCount);
        std::vector<uint32_t> optimizedLeafIndices(indices.size());
        meshopt_optimizeVertexCache(optimizedLeafIndices.data(), indices.data(), indices.size(), dag.vertices.positions.size());

        std::vector<std::vector<Meshlet>> leafBatches(leafChunkCount);
        parallelFor(leafChunkCount, [&](size_t chunk)
        {
            const size_t triangleBegin = triangleCount * chunk / leafChunkCount;
            const size_t triangleEnd = triangleCount * (chunk + 1) / leafChunkCount;
            std::span<const uint32_t> chunkIndices(optimizedLeafIndices.data() + triangleBegin * 3, (triangleEnd - triangleBegin) * 3);
            TriangleBatch chunkTriangles = buildTriangleBatch(chunkIndices, dag.vertices, attributeLayout, false);
            leafBatches[chunk] = buildMeshletBatch(
                chunkTriangles.indices, chunkTriangles.positions, chunkTriangles.materialSlots, chunkTriangles.sourceVertexIds, 0, true);
        });

        for (std::vector<Meshlet>& batch : leafBatches)
        {
            for (Meshlet& meshlet : batch)
            {
                meshlet.lodBounds = meshlet.sphereBounds;
                meshlet.lodError = 0.0f;
                dag.meshlets.push_back(std::move(meshlet));
            }
            std::vector<Meshlet>{}.swap(batch);
        }
        assignLeafExternalEdges(dag);
        LOG_INFO("[MeshletDAG] leaf level: {} meshlets", dag.meshlets.size());
        logUvWinding(0, dag.meshlets, dag.vertices);

        uint32_t levelFirstMeshlet = 0;
        size_t levelMeshletCount = dag.meshlets.size();
        uint32_t producedLevel = 1;
        dag.levelCount = 1;
        while (levelMeshletCount > 1)
        {
            const uint32_t sourceLevel = producedLevel - 1;
            std::vector<uint32_t> groupOfMeshlet(levelMeshletCount, 0u);
            size_t groupCount = 1;
            if (levelMeshletCount > kMaxGroupSize)
            {
                std::vector<uint32_t> meshletIndexCounts(levelMeshletCount);
                std::vector<uint32_t> meshletVertexIndices;
                size_t indexCount = 0;
                for (size_t i = 0; i < levelMeshletCount; ++i)
                {
                    const Meshlet& meshlet = dag.meshlets[levelFirstMeshlet + i];
                    meshletIndexCounts[i] = static_cast<uint32_t>(meshlet.triangleIndices.size());
                    indexCount += meshlet.triangleIndices.size();
                }
                meshletVertexIndices.reserve(indexCount);
                for (size_t i = 0; i < levelMeshletCount; ++i)
                {
                    const Meshlet& meshlet = dag.meshlets[levelFirstMeshlet + i];
                    for (uint8_t index : meshlet.triangleIndices)
                        meshletVertexIndices.push_back(meshlet.vertexIds[index]);
                }

                // 不同组独立生成的父层顶点不共享索引，分区时按当前位置恢复跨组邻接关系。
                if (sourceLevel > 0 && !meshletVertexIndices.empty())
                {
                    const auto& positions = dag.vertices.positions;
                    const uint32_t firstVertexIndex = *std::min_element(meshletVertexIndices.begin(), meshletVertexIndices.end());
                    std::vector<uint32_t> positionRemap(positions.size() - firstVertexIndex);
                    meshopt_generatePositionRemap(positionRemap.data(), &positions[firstVertexIndex].x, positionRemap.size(), sizeof(float3));
                    for (uint32_t& index : meshletVertexIndices)
                        index = firstVertexIndex + positionRemap[index - firstVertexIndex];
                }

                groupCount = meshopt_partitionClusters(
                    groupOfMeshlet.data(), meshletVertexIndices.data(), meshletVertexIndices.size(),
                    meshletIndexCounts.data(), levelMeshletCount,
                    &dag.vertices.positions[0].x, dag.vertices.positions.size(), sizeof(float3),
                    kTargetGroupSize
                );
            }

            std::vector<std::vector<uint32_t>> groupMeshlets(groupCount);
            for (size_t i = 0; i < levelMeshletCount; ++i)
                groupMeshlets[groupOfMeshlet[i]].push_back(static_cast<uint32_t>(i));

            std::vector<GroupSimplifyResult> groupResults(groupCount);
            parallelFor(groupCount, [&](size_t groupIndex)
            {
                const std::vector<uint32_t>& members = groupMeshlets[groupIndex];

                const MergedCluster merged = mergeGroupMeshlets(dag, members, levelFirstMeshlet);
                const size_t maxParents = (merged.triangles.indices.size() / 3 + kMaxMeshletTriangles * 2 - 1)
                    / (kMaxMeshletTriangles * 2);
                GroupSimplifyResult& result = groupResults[groupIndex];
                thread_local MergedCluster simplified;
                thread_local std::vector<uint32_t> vertexRemap;
                float simplifyError = 0.0f;
                for (size_t targetSize = kMaxMeshletTriangles - 2; ; targetSize -= 2, ++result.retryCount)
                {
                    simplified = merged;
                    const uint32_t targetTriangles = static_cast<uint32_t>(maxParents * targetSize);
                    simplifyError = simplifyMergedCluster(simplified, targetTriangles, 0.0f, 0);
                    const bool isLastAttempt = (targetSize <= kMaxMeshletTriangles / 2);
                    if (!isLastAttempt && (simplified.triangles.indices.size() / 3) > maxParents * kMaxMeshletTriangles)
                        continue;

                    splitSimplifiedCluster(simplified, producedLevel, result.meshlets, vertexRemap);
                    if (result.meshlets.size() <= maxParents || isLastAttempt)
                        break;
                }

                result.newVertices = MeshletVertexData{};
                for (uint32_t vertex = 0; vertex < simplified.triangles.positions.size(); ++vertex)
                    appendSimplifiedVertex(result.newVertices, simplified.triangles, vertex, dag.vertices, simplified.layout);
                for (Meshlet& meshlet : result.meshlets)
                    for (uint32_t& vertex : meshlet.vertexIds)
                        vertex = kNewVertexFlag | vertexRemap[vertex];

                std::sort(result.meshlets.begin(), result.meshlets.end(), [](const Meshlet& a, const Meshlet& b)
                {
                    if (a.vertexIds != b.vertexIds) return a.vertexIds < b.vertexIds;
                    return a.triangleIndices < b.triangleIndices;
                });
                Spheref lodBounds = dag.meshlets[levelFirstMeshlet + members[0]].lodBounds;
                float parentLodError = dag.meshlets[levelFirstMeshlet + members[0]].lodError;
                for (size_t i = 1; i < members.size(); ++i)
                {
                    const Meshlet& member = dag.meshlets[levelFirstMeshlet + members[i]];
                    lodBounds += member.lodBounds;
                    parentLodError = std::max(parentLodError, member.lodError);
                }
                result.lodBounds = lodBounds;
                result.parentLodError = std::max(parentLodError, simplifyError);
            });

            const uint32_t parentLevelFirstMeshlet = static_cast<uint32_t>(dag.meshlets.size());
            for (size_t groupIndex = 0; groupIndex < groupCount; ++groupIndex)
            {
                GroupSimplifyResult& result = groupResults[groupIndex];
                const uint32_t groupId = static_cast<uint32_t>(dag.groups.size());

                MeshletGroup group;
                group.lodBounds = result.lodBounds;
                group.parentLodError = result.parentLodError;
                group.level = sourceLevel;
                group.meshlets.reserve(groupMeshlets[groupIndex].size());
                for (uint32_t member : groupMeshlets[groupIndex])
                {
                    uint32_t meshletId = levelFirstMeshlet + member;
                    dag.meshlets[meshletId].group = groupId;
                    group.meshlets.push_back(meshletId);
                }
                dag.groups.push_back(std::move(group));

                const uint32_t newVertexBase = static_cast<uint32_t>(dag.vertices.positions.size());
                appendVertices(dag.vertices, result.newVertices);
                assert(dag.vertices.positions.size() < kNewVertexFlag);
                auto resolveVertexId = [newVertexBase](uint32_t id)
                {
                    return (id & kNewVertexFlag) ? newVertexBase + (id & ~kNewVertexFlag) : id;
                    uint32_t retryCount = 0;
        };

                for (Meshlet& meshlet : result.meshlets)
                {
                    for (uint32_t& vertexId : meshlet.vertexIds)
                        vertexId = resolveVertexId(vertexId);
                    meshlet.lodBounds = result.lodBounds;
                    meshlet.lodError = result.parentLodError;
                    meshlet.generatingGroup = groupId;
                    dag.meshlets.push_back(std::move(meshlet));
                }
            }
            dag.levelCount = producedLevel + 1;
            const size_t parentLevelMeshletCount = dag.meshlets.size() - parentLevelFirstMeshlet;
            uint32_t maxRetries = 0;
            double lodErrorSum = 0.0;
            float maxLodError = 0.0f;
            for (const GroupSimplifyResult& result : groupResults)
            {
                maxRetries = std::max(maxRetries, result.retryCount);
                lodErrorSum += static_cast<double>(result.parentLodError) * static_cast<double>(result.meshlets.size());
                maxLodError = std::max(maxLodError, result.parentLodError);
            }
            const double avgLodError = parentLevelMeshletCount > 0 ? lodErrorSum / static_cast<double>(parentLevelMeshletCount) : 0.0;
            LOG_INFO(
                "[MeshletDAG] level {}: {} meshlets, {} groups, maxRetries {}, avgLodError {:.6g}, maxLodError {:.6g}, {:.1f}s",
                producedLevel, parentLevelMeshletCount, groupCount, maxRetries, avgLodError, maxLodError, elapsedSeconds(start)
            );
            logUvWinding(producedLevel, std::span<const Meshlet>(dag.meshlets).subspan(parentLevelFirstMeshlet), dag.vertices);

            if (parentLevelMeshletCount >= levelMeshletCount)
            {
                LOG_INFO("[MeshletDAG] converged at level {} ({} -> {} meshlets)", producedLevel, levelMeshletCount, parentLevelMeshletCount);
                break;
            }

            if (producedLevel >= kMaxLevels)
            {
                LOG_INFO("[MeshletDAG] reached max level {}", kMaxLevels);
                break;
            }

            levelFirstMeshlet = parentLevelFirstMeshlet;
            levelMeshletCount = parentLevelMeshletCount;
            ++producedLevel;
        }

        partitionRootMeshlets(dag);
        LOG_INFO("[MeshletDAG] done: {} levels, {} meshlets, {} groups, {:.1f}s", dag.levelCount, dag.meshlets.size(), dag.groups.size(), elapsedSeconds(start));
        return dag;
    }
}
