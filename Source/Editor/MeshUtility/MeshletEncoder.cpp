#include "MeshletEncoder.h"

#include <glm/glm.hpp>

#include <Core/Common/LogSystem.h>

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cassert>
#include <cmath>
#include <cstring>
#include <numeric>

namespace hyp::ed
{
    namespace
    {
        constexpr uint32_t kConstrainCacheSize = 1u << vg::kIndexOffsetBits;
        constexpr uint32_t kMaxConstrainVertices = vg::kMaxMeshletTriangles * 3;
        constexpr uint32_t kTriangleMaskWords = (vg::kMaxMeshletTriangles + 31) / 32;
        constexpr uint16_t kUnassignedVertex = 0xFFFF;

        constexpr std::array<int32_t, kConstrainCacheSize> kCacheWeights = {
            577, 616, 641, 512, 614, 635, 478, 651,
            65, 213, 719, 490, 213, 726, 863, 745,
            172, 939, 805, 885, 958, 1208, 1319, 1318,
            1475, 1779, 2342, 159, 2307, 1998, 1211, 932
        };

        constexpr uint32_t kMaxBatchVertices = 32;
        constexpr uint32_t kMaxBatchTriangles = 32;
        constexpr uint32_t kBatchCountBits = 4;
        constexpr uint32_t kBatchTriangleBits = 5;

        uint32_t ceilLogTwo(uint64_t value)
        {
            return value <= 1 ? 0u : static_cast<uint32_t>(std::bit_width(value - 1));
        }

        uint32_t floorLogTwo(uint32_t value)
        {
            return static_cast<uint32_t>(std::bit_width(value)) - 1u;
        }

        float roundToFloat(float value)
        {
            return std::floor(value + 0.5f);
        }

        uint32_t toColorByte(float value)
        {
            const float clamped = std::clamp(value, 0.0f, 1.0f);
            return static_cast<uint32_t>(std::clamp(static_cast<int32_t>(std::floor(clamped * 255.999f)), 0, 255));
        }

        std::vector<uint32_t> getTriangleSlots(const Meshlet& meshlet)
        {
            std::vector<uint32_t> slots(meshlet.getTriangleCount());
            for (const MeshletMaterialRange& range : meshlet.materialRanges)
            {
                for (uint32_t t = range.triangleStart; t < range.triangleStart + range.triangleCount; ++t)
                    slots[t] = range.materialSlot;
            }
            return slots;
        }

        std::vector<MeshletMaterialRange> buildMaterialRanges(std::span<const uint32_t> triangleSlots)
        {
            assert(triangleSlots.size() <= vg::kMaxMeshletTriangles);
            std::vector<MeshletMaterialRange> ranges;
            for (uint32_t t = 0; t < triangleSlots.size(); ++t)
            {
                if (ranges.empty() || ranges.back().materialSlot != triangleSlots[t])
                    ranges.push_back({ static_cast<uint8_t>(t), 1u, triangleSlots[t] });
                else
                    ++ranges.back().triangleCount;
            }
            return ranges;
        }

        void sortTrianglesByMaterial(std::vector<uint16_t>& indices, std::vector<uint32_t>& slots)
        {
            const uint32_t triangleCount = static_cast<uint32_t>(slots.size());
            std::vector<std::pair<uint32_t, uint32_t>> slotCounts;
            for (uint32_t slot : slots)
            {
                auto it = std::find_if(slotCounts.begin(), slotCounts.end(), [slot](const auto& entry) { return entry.first == slot; });
                if (it == slotCounts.end())
                    slotCounts.emplace_back(slot, 1u);
                else
                    ++it->second;
            }
            auto slotCount = [&slotCounts](uint32_t slot)
            {
                return std::find_if(slotCounts.begin(), slotCounts.end(), [slot](const auto& entry) { return entry.first == slot; })->second;
            };

            std::vector<uint32_t> order(triangleCount);
            std::iota(order.begin(), order.end(), 0u);
            std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b)
            {
                const uint32_t countA = slotCount(slots[a]);
                const uint32_t countB = slotCount(slots[b]);
                if (countA != countB)
                    return countA > countB;
                if (slots[a] != slots[b])
                    return slots[a] < slots[b];
                return a < b;
            });

            std::vector<uint16_t> sortedIndices(indices.size());
            std::vector<uint32_t> sortedSlots(triangleCount);
            for (uint32_t i = 0; i < triangleCount; ++i)
            {
                for (uint32_t corner = 0; corner < 3; ++corner)
                    sortedIndices[i * 3 + corner] = indices[order[i] * 3 + corner];
                sortedSlots[i] = slots[order[i]];
            }
            indices = std::move(sortedIndices);
            slots = std::move(sortedSlots);
        }

        void removeDegenerateTriangles(Meshlet& meshlet)
        {
            const uint32_t triangleCount = meshlet.getTriangleCount();
            const std::vector<uint32_t> slots = getTriangleSlots(meshlet);

            std::vector<uint16_t> keptIndices;
            std::vector<uint32_t> keptSlots;
            keptIndices.reserve(meshlet.triangleIndices.size());
            for (uint32_t t = 0; t < triangleCount; ++t)
            {
                const uint16_t i0 = meshlet.triangleIndices[t * 3 + 0];
                const uint16_t i1 = meshlet.triangleIndices[t * 3 + 1];
                const uint16_t i2 = meshlet.triangleIndices[t * 3 + 2];
                if (i0 == i1 || i1 == i2 || i2 == i0)
                    continue;
                keptIndices.push_back(i0);
                keptIndices.push_back(i1);
                keptIndices.push_back(i2);
                keptSlots.push_back(slots[t]);
            }

            if (keptSlots.size() == triangleCount)
                return;

            sortTrianglesByMaterial(keptIndices, keptSlots);
            meshlet.triangleIndices.resize(keptIndices.size());
            for (size_t i = 0; i < keptIndices.size(); ++i)
                meshlet.triangleIndices[i] = static_cast<uint8_t>(keptIndices[i]);
            meshlet.materialRanges = buildMaterialRanges(keptSlots);
        }

        struct ConstrainedGeometry
        {
            std::vector<uint32_t> vertexIds;
            std::vector<uint16_t> indices;
        };

        ConstrainedGeometry constrainTriangles(
            std::span<const uint32_t> oldVertexIds,
            std::span<const uint16_t> oldIndices,
            std::span<const MeshletMaterialRange> ranges)
        {
            const uint32_t triangleCount = static_cast<uint32_t>(oldIndices.size() / 3);
            assert(triangleCount <= vg::kMaxMeshletTriangles);

            std::array<std::array<uint32_t, kTriangleMaskWords>, kMaxConstrainVertices> vertexToTriangleMasks{};
            for (uint32_t i = 0; i < triangleCount; ++i)
            {
                for (uint32_t corner = 0; corner < 3; ++corner)
                    vertexToTriangleMasks[oldIndices[i * 3 + corner]][i >> 5] |= 1u << (i & 31);
            }

            std::array<uint32_t, kTriangleMaskWords> trianglesEnabled{};
            std::array<uint32_t, kTriangleMaskWords> trianglesTouched{};
            std::array<uint16_t, kMaxConstrainVertices> optimizedIndices{};
            std::array<uint16_t, kMaxConstrainVertices> oldToNewVertex;
            std::array<uint16_t, kMaxConstrainVertices> newToOldVertex{};
            oldToNewVertex.fill(kUnassignedVertex);

            uint32_t newVertexCount = 0;
            uint32_t newTriangleCount = 0;

            auto scoreVertex = [&](uint32_t oldVertex)
            {
                const uint16_t newIndex = oldToNewVertex[oldVertex];
                if (newIndex == kUnassignedVertex)
                    return 0;
                const uint32_t cachePosition = (newVertexCount - 1) - newIndex;
                return cachePosition < kConstrainCacheSize ? kCacheWeights[cachePosition] : 0;
            };

            uint32_t rangeStart = 0;
            for (const MeshletMaterialRange& range : ranges)
            {
                assert(rangeStart == range.triangleStart);
                const uint32_t rangeLength = range.triangleCount;

                for (uint32_t i = 0; i < kTriangleMaskWords; ++i)
                {
                    const int32_t rangeStartRelative = static_cast<int32_t>(rangeStart) - static_cast<int32_t>(i * 32);
                    const int32_t bitStart = std::max(rangeStartRelative, 0);
                    const int32_t bitEnd = std::max(rangeStartRelative + static_cast<int32_t>(rangeLength), 0);
                    const uint32_t startMask = bitStart < 32 ? ((1u << bitStart) - 1u) : 0xFFFFFFFFu;
                    const uint32_t endMask = bitEnd < 32 ? ((1u << bitEnd) - 1u) : 0xFFFFFFFFu;
                    trianglesEnabled[i] |= startMask ^ endMask;
                }

                while (true)
                {
                    uint32_t nextTriangle = 0xFFFF;
                    int32_t nextScore = 0;

                    for (uint32_t word = 0; word < kTriangleMaskWords; ++word)
                    {
                        uint32_t candidates = trianglesTouched[word] & trianglesEnabled[word];
                        while (candidates)
                        {
                            const uint32_t bit = static_cast<uint32_t>(std::countr_zero(candidates));
                            candidates &= candidates - 1;
                            const uint32_t triangle = (word << 5) + bit;

                            const int32_t score = scoreVertex(oldIndices[triangle * 3 + 0])
                                + scoreVertex(oldIndices[triangle * 3 + 1])
                                + scoreVertex(oldIndices[triangle * 3 + 2]);
                            if (score > nextScore)
                            {
                                nextTriangle = triangle;
                                nextScore = score;
                            }
                        }
                    }

                    if (nextTriangle == 0xFFFF)
                    {
                        for (uint32_t word = 0; word < kTriangleMaskWords; ++word)
                        {
                            if (trianglesEnabled[word])
                            {
                                nextTriangle = (word << 5) + static_cast<uint32_t>(std::countr_zero(trianglesEnabled[word]));
                                break;
                            }
                        }
                        if (nextTriangle == 0xFFFF)
                            break;
                    }

                    const uint32_t oldIndex0 = oldIndices[nextTriangle * 3 + 0];
                    const uint32_t oldIndex1 = oldIndices[nextTriangle * 3 + 1];
                    const uint32_t oldIndex2 = oldIndices[nextTriangle * 3 + 2];

                    for (uint32_t i = 0; i < kTriangleMaskWords; ++i)
                    {
                        trianglesTouched[i] |= vertexToTriangleMasks[oldIndex0][i]
                            | vertexToTriangleMasks[oldIndex1][i]
                            | vertexToTriangleMasks[oldIndex2][i];
                    }

                    uint16_t& newIndex0 = oldToNewVertex[oldIndex0];
                    uint16_t& newIndex1 = oldToNewVertex[oldIndex1];
                    uint16_t& newIndex2 = oldToNewVertex[oldIndex2];

                    uint32_t testVertexCount = newVertexCount;
                    testVertexCount += (newIndex0 == kUnassignedVertex) + (newIndex1 == kUnassignedVertex) + (newIndex2 == kUnassignedVertex);

                    // 重新分配一个顶点会推高 testVertexCount, 可能把别的顶点挤出窗口, 所以要循环到稳定
                    while (true)
                    {
                        if (newIndex0 != kUnassignedVertex && testVertexCount - newIndex0 >= kConstrainCacheSize)
                        {
                            newIndex0 = kUnassignedVertex;
                            ++testVertexCount;
                            continue;
                        }
                        if (newIndex1 != kUnassignedVertex && testVertexCount - newIndex1 >= kConstrainCacheSize)
                        {
                            newIndex1 = kUnassignedVertex;
                            ++testVertexCount;
                            continue;
                        }
                        if (newIndex2 != kUnassignedVertex && testVertexCount - newIndex2 >= kConstrainCacheSize)
                        {
                            newIndex2 = kUnassignedVertex;
                            ++testVertexCount;
                            continue;
                        }
                        break;
                    }

                    if (newIndex0 == kUnassignedVertex)
                        newIndex0 = static_cast<uint16_t>(newVertexCount++);
                    if (newIndex1 == kUnassignedVertex)
                        newIndex1 = static_cast<uint16_t>(newVertexCount++);
                    if (newIndex2 == kUnassignedVertex)
                        newIndex2 = static_cast<uint16_t>(newVertexCount++);
                    newToOldVertex[newIndex0] = static_cast<uint16_t>(oldIndex0);
                    newToOldVertex[newIndex1] = static_cast<uint16_t>(oldIndex1);
                    newToOldVertex[newIndex2] = static_cast<uint16_t>(oldIndex2);

                    optimizedIndices[newTriangleCount * 3 + 0] = newIndex0;
                    optimizedIndices[newTriangleCount * 3 + 1] = newIndex1;
                    optimizedIndices[newTriangleCount * 3 + 2] = newIndex2;
                    ++newTriangleCount;

                    trianglesEnabled[nextTriangle >> 5] &= ~(1u << (nextTriangle & 31u));
                }
                rangeStart += rangeLength;
            }

            assert(newTriangleCount == triangleCount);

            ConstrainedGeometry result;
            result.indices.assign(optimizedIndices.begin(), optimizedIndices.begin() + newTriangleCount * 3);
            result.vertexIds.resize(newVertexCount);
            for (uint32_t i = 0; i < newVertexCount; ++i)
                result.vertexIds[i] = oldVertexIds[newToOldVertex[i]];
            return result;
        }

        void applyConstrained(Meshlet& meshlet, ConstrainedGeometry&& geometry)
        {
            assert(geometry.vertexIds.size() <= vg::kMaxMeshletVertices);
            meshlet.vertexIds = std::move(geometry.vertexIds);
            meshlet.triangleIndices.resize(geometry.indices.size());
            for (size_t i = 0; i < geometry.indices.size(); ++i)
                meshlet.triangleIndices[i] = static_cast<uint8_t>(geometry.indices[i]);
        }

        void constrainMeshlets(MeshletDAG& dag)
        {
            const size_t originalCount = dag.meshlets.size();
            uint64_t oldTriangles = 0;
            uint64_t oldVertices = 0;
            for (const Meshlet& meshlet : dag.meshlets)
            {
                oldTriangles += meshlet.getTriangleCount();
                oldVertices += meshlet.vertexIds.size();
            }

            std::vector<ConstrainedGeometry> constrained(originalCount);
            parallelFor(originalCount, [&](size_t i)
            {
                Meshlet& meshlet = dag.meshlets[i];
                removeDegenerateTriangles(meshlet);
                if (meshlet.getTriangleCount() == 0)
                    return;
                const std::vector<uint16_t> oldIndices(meshlet.triangleIndices.begin(), meshlet.triangleIndices.end());
                constrained[i] = constrainTriangles(meshlet.vertexIds, oldIndices, meshlet.materialRanges);
            });

            uint64_t emptyMeshlets = 0;
            uint64_t splitMeshlets = 0;
            for (size_t i = 0; i < originalCount; ++i)
            {
                if (dag.meshlets[i].getTriangleCount() == 0)
                {
                    dag.meshlets[i].vertexIds.clear();
                    ++emptyMeshlets;
                    continue;
                }

                if (constrained[i].vertexIds.size() <= vg::kMaxMeshletVertices)
                {
                    applyConstrained(dag.meshlets[i], std::move(constrained[i]));
                    continue;
                }

                ++splitMeshlets;
                const ConstrainedGeometry& whole = constrained[i];
                const uint32_t triangleCount = static_cast<uint32_t>(whole.indices.size() / 3);
                const uint32_t triangleCountA = triangleCount / 2;
                const std::vector<uint32_t> slots = getTriangleSlots(dag.meshlets[i]);
                const std::span<const uint32_t> slotsView = slots;

                auto constrainHalf = [&](uint32_t firstTriangle, uint32_t halfTriangleCount, std::vector<MeshletMaterialRange>& ranges)
                {
                    std::vector<uint16_t> halfIndices(
                        whole.indices.begin() + firstTriangle * 3, whole.indices.begin() + (firstTriangle + halfTriangleCount) * 3);
                    std::vector<uint32_t> halfSlots(
                        slotsView.begin() + firstTriangle, slotsView.begin() + firstTriangle + halfTriangleCount);
                    sortTrianglesByMaterial(halfIndices, halfSlots);
                    ranges = buildMaterialRanges(halfSlots);
                    return constrainTriangles(whole.vertexIds, halfIndices, ranges);
                };

                std::vector<MeshletMaterialRange> rangesA;
                std::vector<MeshletMaterialRange> rangesB;
                ConstrainedGeometry halfA = constrainHalf(0, triangleCountA, rangesA);
                ConstrainedGeometry halfB = constrainHalf(triangleCountA, triangleCount - triangleCountA, rangesB);

                Meshlet meshletB = dag.meshlets[i];
                meshletB.materialRanges = rangesB;
                applyConstrained(meshletB, std::move(halfB));

                dag.meshlets[i].materialRanges = rangesA;
                applyConstrained(dag.meshlets[i], std::move(halfA));

                const uint32_t newIndex = static_cast<uint32_t>(dag.meshlets.size());
                dag.groups[meshletB.group].meshlets.push_back(newIndex);
                dag.meshlets.push_back(std::move(meshletB));
            }

            uint64_t newTriangles = 0;
            uint64_t newVertices = 0;
            for (const Meshlet& meshlet : dag.meshlets)
            {
                newTriangles += meshlet.getTriangleCount();
                newVertices += meshlet.vertexIds.size();
            }
            LOG_INFO(
                "[MeshletEncode] constrain: {} meshlets, {} triangles, {} vertices -> {} meshlets, {} triangles, {} vertices ({} split, {} empty)",
                originalCount, oldTriangles, oldVertices, dag.meshlets.size(), newTriangles, newVertices, splitMeshlets, emptyMeshlets
            );
        }

        uint64_t countWindowViolations(const MeshletDAG& dag)
        {
            uint64_t violations = 0;
            for (const Meshlet& meshlet : dag.meshlets)
            {
                uint32_t maxVertex = 0;
                for (uint32_t t = 0; t < meshlet.getTriangleCount(); ++t)
                {
                    for (uint32_t corner = 0; corner < 3; ++corner)
                        maxVertex = std::max<uint32_t>(maxVertex, meshlet.triangleIndices[t * 3 + corner]);
                    for (uint32_t corner = 0; corner < 3; ++corner)
                    {
                        if (maxVertex - meshlet.triangleIndices[t * 3 + corner] >= kConstrainCacheSize)
                            ++violations;
                    }
                }
            }
            return violations;
        }

        std::vector<std::vector<uint8_t>> buildVertexReuseBatches(const Meshlet& meshlet)
        {
            std::vector<std::vector<uint8_t>> result;
            result.reserve(meshlet.materialRanges.size());
            for (const MeshletMaterialRange& range : meshlet.materialRanges)
            {
                std::vector<uint8_t>& batches = result.emplace_back();
                std::bitset<vg::kMaxMeshletVertices> used;
                uint32_t uniqueVertices = 0;
                uint32_t triangles = 0;
                const uint32_t end = range.triangleStart + range.triangleCount;

                for (uint32_t t = range.triangleStart; t < end; ++t)
                {
                    const uint8_t v0 = meshlet.triangleIndices[t * 3 + 0];
                    const uint8_t v1 = meshlet.triangleIndices[t * 3 + 1];
                    const uint8_t v2 = meshlet.triangleIndices[t * 3 + 2];
                    const uint32_t newVertices = uint32_t(!used[v0]) + uint32_t(!used[v1]) + uint32_t(!used[v2]);

                    if (uniqueVertices + newVertices > kMaxBatchVertices)
                    {
                        batches.push_back(static_cast<uint8_t>(triangles));
                        uniqueVertices = 0;
                        triangles = 0;
                        used.reset();
                        --t;
                        continue;
                    }

                    used[v0] = true;
                    used[v1] = true;
                    used[v2] = true;
                    uniqueVertices += newVertices;
                    ++triangles;

                    if (triangles == kMaxBatchTriangles)
                    {
                        batches.push_back(static_cast<uint8_t>(triangles));
                        uniqueVertices = 0;
                        triangles = 0;
                        used.reset();
                    }
                }

                if (triangles > 0)
                    batches.push_back(static_cast<uint8_t>(triangles));
            }
            return result;
        }

        uint32_t calcVertReuseBatchInfoDwords(const std::vector<std::vector<uint8_t>>& batchTriangleCounts)
        {
            uint32_t bits = 0;
            for (const std::vector<uint8_t>& batches : batchTriangleCounts)
                bits += kBatchCountBits + static_cast<uint32_t>(batches.size()) * kBatchTriangleBits;
            if (batchTriangleCounts.size() < 3)
                bits += kBatchCountBits * (3 - static_cast<uint32_t>(batchTriangleCounts.size()));
            return (bits + 31) / 32;
        }

        float calcEdgeLength(const MeshletDAG& dag, const Meshlet& meshlet)
        {
            float maxLengthSquared = 0.0f;
            for (uint32_t t = 0; t < meshlet.getTriangleCount(); ++t)
            {
                const float3 p[3] = {
                    dag.vertices.positions[meshlet.vertexIds[meshlet.triangleIndices[t * 3 + 0]]],
                    dag.vertices.positions[meshlet.vertexIds[meshlet.triangleIndices[t * 3 + 1]]],
                    dag.vertices.positions[meshlet.vertexIds[meshlet.triangleIndices[t * 3 + 2]]],
                };
                for (uint32_t e = 0; e < 3; ++e)
                {
                    const float3 edge = p[(e + 1) % 3] - p[e];
                    maxLengthSquared = std::max(maxLengthSquared, glm::dot(edge, edge));
                }
            }
            return std::sqrt(maxLengthSquared);
        }

        int32_t quantizePositions(const MeshletDAG& dag, const MeshletEncodeSettings& settings, std::vector<MeshletEncodingInfo>& infos)
        {
            constexpr int64_t kMaxQuantizedValue = (int64_t(1) << vg::kMaxPositionBits) - 1;
            constexpr float kFloatIntMin = -2147483648.0f;
            constexpr float kFloatIntMax = 2147483520.0f;

            parallelFor(dag.meshlets.size(), [&](size_t i)
            {
                const Meshlet& meshlet = dag.meshlets[i];
                MeshletEncodingInfo& info = infos[i];
                if (meshlet.vertexIds.empty())
                    return;
                float3 boundsMin(std::numeric_limits<float>::max());
                float3 boundsMax(std::numeric_limits<float>::lowest());
                for (uint32_t vertexId : meshlet.vertexIds)
                {
                    boundsMin = glm::min(boundsMin, dag.vertices.positions[vertexId]);
                    boundsMax = glm::max(boundsMax, dag.vertices.positions[vertexId]);
                }
                info.boundsMin = boundsMin;
                info.boundsMax = boundsMax;
            });

            int32_t precision = settings.positionPrecision;
            if (precision == kAutoPositionPrecision)
            {
                double totalLogSize = 0.0;
                int32_t totalCount = 0;
                for (size_t i = 0; i < dag.meshlets.size(); ++i)
                {
                    const Meshlet& meshlet = dag.meshlets[i];
                    if (meshlet.level != 0 || meshlet.vertexIds.empty())
                        continue;
                    const float3 extent = (infos[i].boundsMax - infos[i].boundsMin) * 0.5f;
                    const float extentSize = glm::length(extent);
                    if (extentSize > 0.0f)
                    {
                        totalLogSize += std::log2(extentSize);
                        ++totalCount;
                    }
                }
                const double averageLogSize = totalCount > 0 ? totalLogSize / totalCount : 0.0;
                precision = 7 - static_cast<int32_t>(std::floor(averageLogSize + 0.5));
                // 米制下兜底到亚毫米级(2^-11 m ≈ 0.49 mm), 避免大尺寸薄壁网格被过度量化压扁
                precision = std::max(precision, 11);
            }
            precision = std::clamp(precision, vg::kMinPositionPrecision, vg::kMaxPositionPrecision);

            float scale = std::exp2(static_cast<float>(precision));
            for (size_t i = 0; i < dag.meshlets.size(); ++i)
            {
                if (dag.meshlets[i].vertexIds.empty())
                    continue;
                const MeshletEncodingInfo& info = infos[i];
                while (true)
                {
                    bool fits = true;
                    for (uint32_t axis = 0; axis < 3; ++axis)
                    {
                        const float minValue = roundToFloat(info.boundsMin[axis] * scale);
                        const float maxValue = roundToFloat(info.boundsMax[axis] * scale);
                        if (minValue < kFloatIntMin || maxValue > kFloatIntMax
                            || static_cast<int64_t>(maxValue) - static_cast<int64_t>(minValue) > kMaxQuantizedValue)
                            fits = false;
                    }
                    if (fits)
                        break;

                    if (precision <= vg::kMinPositionPrecision)
                    {
                        LOG_ERROR("[MeshletEncode] meshlet {} does not fit the position range at the minimum precision", i);
                        break;
                    }
                    scale *= 0.5f;
                    --precision;
                }
            }

            const float inverseScale = 1.0f / scale;
            parallelFor(dag.meshlets.size(), [&](size_t i)
            {
                const Meshlet& meshlet = dag.meshlets[i];
                MeshletEncodingInfo& info = infos[i];
                if (meshlet.vertexIds.empty())
                    return;

                std::vector<int32_t> quantized(meshlet.vertexIds.size() * 3);
                int32_t minValue[3] = { std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::max() };
                int32_t maxValue[3] = { std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::min() };
                for (size_t v = 0; v < meshlet.vertexIds.size(); ++v)
                {
                    const float3& position = dag.vertices.positions[meshlet.vertexIds[v]];
                    for (uint32_t axis = 0; axis < 3; ++axis)
                    {
                        const int32_t value = static_cast<int32_t>(roundToFloat(position[axis] * scale));
                        quantized[v * 3 + axis] = value;
                        minValue[axis] = std::min(minValue[axis], value);
                        maxValue[axis] = std::max(maxValue[axis], value);
                    }
                }

                info.positionPrecision = precision;
                info.quantizedPositions.resize(quantized.size());
                for (uint32_t axis = 0; axis < 3; ++axis)
                {
                    info.positionStart[axis] = minValue[axis];
                    info.positionBits[axis] = ceilLogTwo(static_cast<uint64_t>(static_cast<int64_t>(maxValue[axis]) - minValue[axis] + 1));
                    assert(info.positionBits[axis] <= vg::kMaxPositionBits);
                    info.boundsMin[axis] = static_cast<float>(minValue[axis]) * inverseScale;
                    info.boundsMax[axis] = static_cast<float>(maxValue[axis]) * inverseScale;
                }
                for (size_t v = 0; v < meshlet.vertexIds.size(); ++v)
                {
                    for (uint32_t axis = 0; axis < 3; ++axis)
                        info.quantizedPositions[v * 3 + axis] = static_cast<uint32_t>(quantized[v * 3 + axis] - minValue[axis]);
                }
            });
            return precision;
        }

        void calculateEncodingInfo(
            const MeshletDAG& dag, const Meshlet& meshlet, MeshletEncodingInfo& info,
            uint32_t normalPrecision, uint32_t tangentPrecision, uint32_t texCoordCount)
        {
            const uint32_t vertexCount = static_cast<uint32_t>(meshlet.vertexIds.size());
            const uint32_t triangleCount = meshlet.getTriangleCount();
            const uint32_t materialRangeCount = static_cast<uint32_t>(meshlet.materialRanges.size());
            const bool hasTangents = !dag.vertices.tangents.empty();
            const bool hasColors = !dag.vertices.colors.empty();

            info.bitsPerIndex = (vertexCount > 1 && triangleCount > 1) ? floorLogTwo(vertexCount - 1) + 1 : 1;
            info.normalPrecision = normalPrecision;
            info.tangentPrecision = tangentPrecision;
            info.bitsPerAttribute = 2 * normalPrecision;
            if (hasTangents)
                info.bitsPerAttribute += 1 + tangentPrecision;

            info.colorMode = vg::kVertexColorModeConstant;
            for (uint32_t channel = 0; channel < 4; ++channel)
            {
                info.colorMin[channel] = 255;
                info.colorBits[channel] = 0;
            }
            if (hasColors)
            {
                int32_t minColor[4] = { 255, 255, 255, 255 };
                int32_t maxColor[4] = { 0, 0, 0, 0 };
                for (uint32_t vertexId : meshlet.vertexIds)
                {
                    const float4& color = dag.vertices.colors[vertexId];
                    for (uint32_t channel = 0; channel < 4; ++channel)
                    {
                        const int32_t value = static_cast<int32_t>(toColorByte(color[channel]));
                        minColor[channel] = std::min(minColor[channel], value);
                        maxColor[channel] = std::max(maxColor[channel], value);
                    }
                }
                uint32_t totalBits = 0;
                for (uint32_t channel = 0; channel < 4; ++channel)
                {
                    info.colorMin[channel] = minColor[channel];
                    info.colorBits[channel] = ceilLogTwo(static_cast<uint64_t>(maxColor[channel] - minColor[channel] + 1));
                    totalBits += info.colorBits[channel];
                }
                info.bitsPerAttribute += totalBits;
                if (totalBits > 0)
                    info.colorMode = vg::kVertexColorModeVariable;
            }

            for (uint32_t texCoordIndex = 0; texCoordIndex < texCoordCount; ++texCoordIndex)
            {
                const std::vector<float2>& texCoords = dag.vertices.texCoords[texCoordIndex];
                uint32_t minTexCoord[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu };
                uint32_t maxTexCoord[2] = { 0, 0 };
                for (uint32_t vertexId : meshlet.vertexIds)
                {
                    const float2 uv = texCoords.empty() ? float2(0.0f) : texCoords[vertexId];
                    for (uint32_t axis = 0; axis < 2; ++axis)
                    {
                        const uint32_t encoded = encodeTexCoordFloat(uv[axis], vg::kTexCoordMantissaBits);
                        minTexCoord[axis] = std::min(minTexCoord[axis], encoded);
                        maxTexCoord[axis] = std::max(maxTexCoord[axis], encoded);
                    }
                }
                MeshletTexCoordInfo& texCoordInfo = info.texCoords[texCoordIndex];
                for (uint32_t axis = 0; axis < 2; ++axis)
                {
                    texCoordInfo.min[axis] = minTexCoord[axis];
                    texCoordInfo.bits[axis] = ceilLogTwo(static_cast<uint64_t>(maxTexCoord[axis] - minTexCoord[axis]) + 1);
                    info.bitsPerAttribute += texCoordInfo.bits[axis];
                }
            }

            info.batchTriangleCounts = buildVertexReuseBatches(meshlet);
            info.edgeLength = calcEdgeLength(dag, meshlet);

            const uint32_t positionBitsPerVertex = info.positionBits[0] + info.positionBits[1] + info.positionBits[2];
            MeshletSectionSizes& sizes = info.sizes;
            sizes.materialTable = materialRangeCount > 3 ? materialRangeCount * sizeof(uint32_t) : 0;
            sizes.vertReuseBatchInfo = (triangleCount > 0 && materialRangeCount > 3)
                ? calcVertReuseBatchInfoDwords(info.batchTriangleCounts) * sizeof(uint32_t) : 0;
            sizes.decodeInfo = texCoordCount * 2 * sizeof(uint32_t);
            sizes.index = (triangleCount * (info.bitsPerIndex + vg::kIndexOffsetBits * 2) + 31) / 32 * 4;
            sizes.position = (vertexCount * positionBitsPerVertex + 31) / 32 * 4;
            sizes.attribute = (vertexCount * info.bitsPerAttribute + 31) / 32 * 4;
        }
    }

    uint32_t encodeTexCoordFloat(float value, uint32_t mantissaBits)
    {
        if (!std::isfinite(value))
            value = 0.0f;

        const uint32_t signBitPosition = vg::kTexCoordExponentBits + mantissaBits;
        uint32_t floatBits;
        std::memcpy(&floatBits, &value, sizeof(floatBits));
        const uint32_t absFloatBits = floatBits & 0x7FFFFFFFu;

        uint32_t result;
        if (absFloatBits < 0x3F800000u)
        {
            float absFloat;
            std::memcpy(&absFloat, &absFloatBits, sizeof(absFloat));
            result = static_cast<uint32_t>(static_cast<double>(absFloat * static_cast<float>(1u << mantissaBits)) + 0.5);
        }
        else
        {
            const uint32_t shift = 23 - mantissaBits;
            const uint32_t biased = (absFloatBits - 0x3F000000u) + (1u << (shift - 1));
            result = std::min(biased >> shift, (1u << signBitPosition) - 1u);
        }

        const uint32_t signMask = (1u << signBitPosition) - (floatBits >> 31u);
        return result ^ signMask;
    }

    MeshletEncodeResult encodeMeshlets(MeshletDAG& dag, const MeshletEncodeSettings& settings)
    {
        constrainMeshlets(dag);
        LOG_INFO("[MeshletEncode] window violations after constrain: {}", countWindowViolations(dag));

        MeshletEncodeResult result;
        result.meshlets.resize(dag.meshlets.size());
        result.hasTangents = !dag.vertices.tangents.empty();
        for (uint32_t texCoordIndex = 0; texCoordIndex < vg::kMaxTexCoordCount; ++texCoordIndex)
        {
            if (!dag.vertices.texCoords[texCoordIndex].empty())
                result.texCoordCount = texCoordIndex + 1;
        }

        result.positionPrecision = quantizePositions(dag, settings, result.meshlets);
        result.normalPrecision = settings.normalPrecision < 0
            ? 8 : std::clamp<int32_t>(settings.normalPrecision, 0, vg::kMaxNormalPrecision);
        result.tangentPrecision = !result.hasTangents ? 0
            : (settings.tangentPrecision < 0 ? 7 : std::clamp<int32_t>(settings.tangentPrecision, 0, vg::kMaxTangentPrecision));

        parallelFor(dag.meshlets.size(), [&](size_t i)
        {
            if (dag.meshlets[i].vertexIds.empty())
                return;
            calculateEncodingInfo(
                dag, dag.meshlets[i], result.meshlets[i],
                static_cast<uint32_t>(result.normalPrecision), static_cast<uint32_t>(result.tangentPrecision), result.texCoordCount
            );
        });

        uint64_t totalBytes = 0;
        for (const MeshletEncodingInfo& info : result.meshlets)
        {
            totalBytes += sizeof(vg::MeshletHeader) + info.sizes.materialTable + info.sizes.vertReuseBatchInfo
                + info.sizes.decodeInfo + info.sizes.index + info.sizes.position + info.sizes.attribute;
        }
        LOG_INFO(
            "[MeshletEncode] position precision {}, normal precision {}, tangent precision {}, {} uv sets, GPU size {:.2f} MiB",
            result.positionPrecision, result.normalPrecision, result.tangentPrecision, result.texCoordCount,
            static_cast<double>(totalBytes) / (1024.0 * 1024.0)
        );
        return result;
    }
}
