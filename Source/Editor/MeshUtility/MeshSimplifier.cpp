#include "MeshSimplifier.h"

#include <Core/Common/LogSystem.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cassert>
#include <cmath>
#include <tuple>
#include <unordered_map>

namespace hyp::ed
{
    namespace
    {
        size_t hashPosition(float3 position) { return EdgeHash::hash(position, float3(0.0f)); }
    }

    uint32_t DisjointSet::add()
    {
        uint32_t index = static_cast<uint32_t>(parent.size());
        parent.push_back(index);
        return index;
    }

    uint32_t DisjointSet::find(uint32_t index)
    {
        assert(index < parent.size());
        uint32_t root = index;
        while (parent[root] != root) root = parent[root];
        while (parent[index] != index)
        {
            uint32_t next = parent[index];
            parent[index] = root;
            index = next;
        }
        return root;
    }

    void DisjointSet::unite(uint32_t a, uint32_t b)
    {
        a = find(a); b = find(b);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
    }

    HashTable::HashTable(size_t bucketCount) { clear(bucketCount, 0); }

    void HashTable::clear(size_t bucketCount, size_t itemCount)
    {
        buckets.assign(std::max<size_t>(bucketCount, 1), invalid);
        links.assign(itemCount, invalid);
    }

    void HashTable::add(size_t hash, uint32_t index)
    {
        if (index >= links.size()) links.resize(static_cast<size_t>(index) + 1, invalid);
        size_t bucket = hash % buckets.size();
        links[index] = buckets[bucket];
        buckets[bucket] = index;
    }

    void HashTable::remove(size_t hash, uint32_t index)
    {
        uint32_t* link = &buckets[hash % buckets.size()];
        while (*link != invalid)
        {
            if (*link == index)
            {
                *link = links[index];
                links[index] = invalid;
                return;
            }
            link = &links[*link];
        }
    }

    uint32_t HashTable::first(size_t hash) const { return buckets[hash % buckets.size()]; }
    uint32_t HashTable::next(uint32_t index) const { return links[index]; }

    bool BinaryHeap::less(uint32_t a, uint32_t b) const
    {
        return values[a] < values[b] || (values[a] == values[b] && a < b);
    }

    void BinaryHeap::swapEntries(size_t a, size_t b)
    {
        std::swap(heap[a], heap[b]);
        positions[heap[a]] = static_cast<uint32_t>(a);
        positions[heap[b]] = static_cast<uint32_t>(b);
    }

    void BinaryHeap::siftUp(size_t p)
    {
        while (p > 0)
        {
            size_t parent = (p - 1) / 2;
            if (!less(heap[p], heap[parent])) break;
            swapEntries(p, parent); p = parent;
        }
    }

    void BinaryHeap::siftDown(size_t p)
    {
        for (;;)
        {
            size_t child = p * 2 + 1;
            if (child >= heap.size()) break;
            if (child + 1 < heap.size() && less(heap[child + 1], heap[child])) ++child;
            if (!less(heap[child], heap[p])) break;
            swapEntries(p, child); p = child;
        }
    }

    void BinaryHeap::set(uint32_t index, double value)
    {
        if (index >= positions.size())
        {
            positions.resize(static_cast<size_t>(index) + 1, HashTable::invalid);
            values.resize(static_cast<size_t>(index) + 1);
        }
        if (!std::isfinite(value)) value = std::numeric_limits<double>::infinity();
        values[index] = value;
        if (positions[index] == HashTable::invalid)
        {
            positions[index] = static_cast<uint32_t>(heap.size());
            heap.push_back(index);
        }
        siftUp(positions[index]);
        siftDown(positions[index]);
    }

    void BinaryHeap::remove(uint32_t index)
    {
        if (index >= positions.size() || positions[index] == HashTable::invalid) return;
        size_t p = positions[index];
        swapEntries(p, heap.size() - 1);
        heap.pop_back(); positions[index] = HashTable::invalid;
        if (p < heap.size())
        {
            uint32_t moved = heap[p];
            siftUp(p); siftDown(positions[moved]);
        }
    }

    size_t EdgeHash::hash(float3 start, float3 end)
    {
        size_t h = 1469598103934665603ull;
        for (float value : {start.x, start.y, start.z, end.x, end.y, end.z})
        {
            uint32_t bits = value == 0.0f ? 0u : std::bit_cast<uint32_t>(value);
            h = (h ^ bits) * static_cast<size_t>(1099511628211ull);
        }
        return h;
    }

    Adjacency::Adjacency(std::span<const float3> positions, std::span<const uint32_t> indices)
        : offsets(indices.size() + 1, 0)
    {
        assert(indices.size() % 3 == 0);
        HashTable edges(indices.size());
        auto nextCorner = [](uint32_t c) { return c - c % 3 + (c + 1) % 3; };
        for (uint32_t c = 0; c < indices.size(); ++c)
        {
            assert(indices[c] < positions.size());
            edges.add(EdgeHash::hash(positions[indices[c]], positions[indices[nextCorner(c)]]), c);
        }
        for (uint32_t c = 0; c < indices.size(); ++c)
        {
            float3 a = positions[indices[c]], b = positions[indices[nextCorner(c)]];
            size_t start = corners.size();
            for (uint32_t other = edges.first(EdgeHash::hash(b, a)); other != HashTable::invalid; other = edges.next(other))
            {
                if (other / 3 != c / 3 && positions[indices[other]] == b && positions[indices[nextCorner(other)]] == a)
                    corners.push_back(other);
            }
            std::sort(corners.begin() + start, corners.end());
            offsets[c + 1] = static_cast<uint32_t>(corners.size());
        }
    }

    std::span<const uint32_t> Adjacency::adjacent(uint32_t corner) const
    {
        assert(corner + 1 < offsets.size());
        return std::span<const uint32_t>(corners).subspan(offsets[corner], offsets[corner + 1] - offsets[corner]);
    }

    MeshSimplifier::MeshSimplifier(float* vertices, uint32_t vertexCount, uint32_t* indices,
        uint32_t indexCount, int32_t* materialIndices, uint32_t attributeCount)
        : vertices(vertices), indices(indices), materialIndices(materialIndices), vertexCount(vertexCount),
          triangleCount(indexCount / 3), attributeCount(attributeCount), remainingVertices(0),
          remainingTriangles(indexCount / 3), vertexReferences(vertexCount, 0),
          removedTriangles(indexCount / 3, 0), lockedVertices(vertexCount, 0)
    {
        assert(indexCount % 3 == 0);
        triQuadrics.resize(triangleCount, AttributeQuadric(attributeCount));
        edgeQuadrics.resize(indexCount);
        edgeQuadricsValid.resize(indexCount, 0);
        vertHash.clear(vertexCount, vertexCount);
        cornerHash.clear(indexCount, indexCount);
        for (uint32_t i = 0; i < indexCount; ++i)
        {
            assert(indices[i] < vertexCount);
            if (vertexReferences[indices[i]]++ == 0)
            {
                ++remainingVertices;
                vertHash.add(hashPosition(position(indices[i])), indices[i]);
            }
            cornerHash.add(hashPosition(position(indices[i])), i);
        }
    }

    float3 MeshSimplifier::position(uint32_t vertex) const
    {
        const float* p = vertices + static_cast<size_t>(vertex) * (3 + attributeCount);
        return float3(p[0], p[1], p[2]);
    }

    void MeshSimplifier::lockPosition(const float3& p)
    {
        for (uint32_t i = vertHash.first(hashPosition(p)); i != HashTable::invalid; i = vertHash.next(i))
            if (position(i) == p) lockedVertices[i] = 1;
    }

    bool MeshSimplifier::addUniquePair(Pair& pair, uint32_t index)
    {
        size_t hash0 = hashPosition(pair.position0), hash1 = hashPosition(pair.position1);
        if (hash0 > hash1 || (hash0 == hash1 &&
            std::tie(pair.position1.x, pair.position1.y, pair.position1.z) <
            std::tie(pair.position0.x, pair.position0.y, pair.position0.z)))
        {
            std::swap(hash0, hash1);
            std::swap(pair.position0, pair.position1);
        }
        for (uint32_t other = pairHash0.first(hash0); other != HashTable::invalid; other = pairHash0.next(other))
        {
            assert(other != index);
            if (pairs[other].position0 == pair.position0 && pairs[other].position1 == pair.position1) return false;
        }
        pairHash0.add(hash0, index);
        pairHash1.add(hash1, index);
        return true;
    }

    void MeshSimplifier::beginMovePosition(float3 p)
    {
        size_t hash = hashPosition(p);
        for (uint32_t v = vertHash.first(hash); v != HashTable::invalid; )
        {
            uint32_t next = vertHash.next(v);
            if (position(v) == p) { vertHash.remove(hash, v); movedVertices.push_back(v); }
            v = next;
        }
        for (uint32_t c = cornerHash.first(hash); c != HashTable::invalid; )
        {
            uint32_t next = cornerHash.next(c);
            if (position(indices[c]) == p) { cornerHash.remove(hash, c); movedCorners.push_back(c); }
            c = next;
        }
        auto removePairs = [&](HashTable& table, bool first)
        {
            for (uint32_t i = table.first(hash); i != HashTable::invalid; )
            {
                uint32_t next = table.next(i);
                Pair& pair = pairs[i];
                if ((first ? pair.position0 : pair.position1) == p)
                {
                    pairHash0.remove(hashPosition(pair.position0), i);
                    pairHash1.remove(hashPosition(pair.position1), i);
                    movedPairs.push_back(i);
                }
                i = next;
            }
        };
        removePairs(pairHash0, true);
        removePairs(pairHash1, false);
    }

    void MeshSimplifier::endMovePositions()
    {
        for (uint32_t v : movedVertices) vertHash.add(hashPosition(position(v)), v);
        for (uint32_t c : movedCorners) cornerHash.add(hashPosition(position(indices[c])), c);
        for (uint32_t i : movedPairs)
        {
            Pair& pair = pairs[i];
            if (pair.position0 == pair.position1 || !addUniquePair(pair, i)) pairHeap.remove(i);
        }
        movedVertices.clear(); movedCorners.clear(); movedPairs.clear();
    }

    float MeshSimplifier::evaluateMerge(const float3& position0, const float3& position1, bool moveVertices)
    {
        if (position0 == position1) return 0.0f;
        assert(attributeCount == 0 || attributeWeights);
        const size_t stride = 3 + static_cast<size_t>(attributeCount);
        const auto weights = std::span<const float>(attributeWeights, attributeCount);
        auto attributes = [&](uint32_t v) { return std::span<const float>(vertices + stride * v + 3, attributeCount); };
        auto nextCorner = [](uint32_t c) { return c - c % 3 + (c + 1) % 3; };

        auto& adjacent = scratchAdjacent;
        adjacent.clear();
        scratchWedgeVertices[0].clear();
        scratchWedgeVertices[1].clear();
        wedgeDisjointSet.clear();
        bool locked[2] = {};
        uint32_t degree = 0;
        for (uint32_t side = 0; side < 2; ++side)
        {
            const float3 p = side == 0 ? position0 : position1;
            for (uint32_t corner = cornerHash.first(hashPosition(p)); corner != HashTable::invalid; corner = cornerHash.next(corner))
            {
                uint32_t vertex = indices[corner];
                if (position(vertex) != p) continue;
                ++degree;
                locked[side] |= lockedVertices[vertex] != 0;
                uint32_t tri = corner / 3;
                uint32_t adjacentIndex = static_cast<uint32_t>(adjacent.size());
                for (uint32_t i = 0; i < adjacent.size(); ++i)
                {
                    if (adjacent[i] == tri) { adjacentIndex = i; break; }
                }
                if (adjacentIndex == adjacent.size())
                {
                    adjacent.push_back(tri);
                    wedgeDisjointSet.add();
                }
                uint32_t existingAdj = HashTable::invalid;
                for (const WedgeVertex& wv : scratchWedgeVertices[side])
                {
                    if (wv.vertex == vertex) { existingAdj = wv.adjacentIndex; break; }
                }
                if (existingAdj == HashTable::invalid)
                    scratchWedgeVertices[side].push_back({vertex, adjacentIndex});
                else
                    wedgeDisjointSet.unite(adjacentIndex, existingAdj);
            }
        }
        if (degree == 0) return 0.0f;
        if (degree == remainingTriangles * 2) return moveVertices ? 0.0f : lockPenalty;

        double penalty = degree > static_cast<uint32_t>(std::max(degreeLimit, 0))
            ? degreePenalty * (static_cast<double>(degree) - degreeLimit) : 0.0;
        if (locked[0] && locked[1]) penalty += lockPenalty;

        auto& wedges = scratchWedges;
        auto& rootToWedge = scratchRootToWedge;
        auto& wedgeOfTriangle = scratchWedgeOfTriangle;
        wedges.clear();
        rootToWedge.clear();
        wedgeOfTriangle.resize(adjacent.size());
        for (uint32_t i = 0; i < adjacent.size(); ++i)
        {
            uint32_t root = wedgeDisjointSet.find(i);
            uint32_t wedgeIdx = HashTable::invalid;
            for (const RootWedgePair& rw : rootToWedge)
            {
                if (rw.root == root) { wedgeIdx = rw.wedge; break; }
            }
            if (wedgeIdx == HashTable::invalid)
            {
                wedgeIdx = static_cast<uint32_t>(wedges.size());
                wedges.emplace_back(attributeCount);
                rootToWedge.push_back({root, wedgeIdx});
            }
            wedgeOfTriangle[i] = wedgeIdx;
            wedges[wedgeIdx].add(triQuadrics[adjacent[i]]);
        }

        QuadricOptimizer optimizer;
        for (const AttributeQuadric& q : wedges) optimizer.addQuadric(q);
        Quadric edgeQuadric;
        float3 boundsMin(std::numeric_limits<float>::max()), boundsMax(-std::numeric_limits<float>::max());
        for (uint32_t tri : adjacent)
        {
            for (uint32_t k = 0; k < 3; ++k)
            {
                uint32_t corner = tri * 3 + k;
                float3 p = position(indices[corner]);
                boundsMin = glm::min(boundsMin, p); boundsMax = glm::max(boundsMax, p);
                float3 q = position(indices[nextCorner(corner)]);
                if (edgeQuadricsValid[corner] && (p == position0 || p == position1 || q == position0 || q == position1))
                    edgeQuadric.add(edgeQuadrics[corner], double3(p));
            }
        }
        optimizer.addQuadric(edgeQuadric);
        auto validPosition = [&](float3 p)
        {
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
            float3 outside = glm::max(glm::max(boundsMin - p, p - boundsMax), float3(0.0f));
            float3 extent = boundsMax - boundsMin;
            if (glm::dot(outside, outside) > 4.0f * glm::dot(extent, extent)) return false;
            for (uint32_t tri : adjacent) if (willTriangleInvert(tri, position0, position1, p)) return false;
            return true;
        };
        float3 newPosition(0.0f);
        if (locked[0] != locked[1])
        {
            newPosition = locked[0] ? position0 : position1;
            if (!validPosition(newPosition)) penalty += inversionPenalty;
        }
        else
        {
            bool valid = optimizer.optimizeVolume(newPosition) && validPosition(newPosition);
            if (!valid) valid = optimizer.optimize(newPosition) && validPosition(newPosition);
            if (!valid) valid = optimizer.optimizeLinear(position0, position1, newPosition) && validPosition(newPosition);
            if (!valid)
            {
                newPosition = (position0 + position1) * 0.5f;
                if (!validPosition(newPosition)) penalty += inversionPenalty;
            }
        }

        wedgeAttributes.assign(wedges.size() * attributeCount, 0.0f);
        bool hasZeroWeights = std::any_of(weights.begin(), weights.end(), [](float w) { return w == 0.0f; });
        if (locked[0] != locked[1] || hasZeroWeights)
        {
            float3 d0 = newPosition - position0, d1 = newPosition - position1;
            uint32_t farthest = glm::dot(d0, d0) > glm::dot(d1, d1) ? 0 : 1;
            for (uint32_t pass = 0; pass < 2; ++pass)
                for (const WedgeVertex& v : scratchWedgeVertices[(farthest + pass) & 1])
                    std::copy(attributes(v.vertex).begin(), attributes(v.vertex).end(),
                        wedgeAttributes.begin() + static_cast<size_t>(wedgeOfTriangle[v.adjacentIndex]) * attributeCount);
        }
        const double edgeError = edgeQuadric.evaluate(double3(newPosition));
        double error = edgeError, surfaceArea = 0.0;
        for (size_t i = 0; i < wedges.size(); ++i)
        {
            const AttributeQuadric& q = wedges[i];
            surfaceArea += q.area;
            if (q.area <= 1e-8) continue;
            auto attrs = std::span<float>(wedgeAttributes).subspan(i * attributeCount, attributeCount);
            double wedgeError = locked[0] != locked[1]
                ? q.evaluate(double3(newPosition), attrs, weights)
                : q.calcAttributesAndEvaluate(double3(newPosition), attrs, weights);
            if (locked[0] == locked[1] && correctAttributes && attributeCount) correctAttributes(attrs.data());
            error += std::min(wedgeError, q.area);
        }
        error = std::min(error, surfaceArea);
        if (adjacent.size() == 1 || (adjacent.size() == 2 && degree == 4)) error = surfaceArea;
        if (maxEdgeLengthFactor > 0.0f)
        {
            double factor = static_cast<double>(maxEdgeLengthFactor) * maxEdgeLengthFactor;
            for (uint32_t tri : adjacent)
            {
                uint32_t count = 0;
                for (uint32_t k = 0; k < 3; ++k)
                {
                    float3 p = position(indices[tri * 3 + k]);
                    count += p == position0 || p == position1;
                }
                if (count != 1) continue;
                for (uint32_t k = 0; k < 3; ++k)
                {
                    float3 p = position(indices[tri * 3 + k]);
                    if (p != position0 && p != position1)
                    {
                        float3 d = newPosition - p;
                        error = std::max(error, static_cast<double>(glm::dot(d, d)) / factor);
                    }
                }
            }
        }
        if (!moveVertices) return static_cast<float>(error + penalty);

        beginMovePosition(position0);
        beginMovePosition(position1);
        for (uint32_t i = 0; i < adjacent.size(); ++i)
        {
            for (uint32_t k = 0; k < 3; ++k)
            {
                uint32_t v = indices[adjacent[i] * 3 + k];
                float3 old = position(v);
                if (old != position0 && old != position1) continue;
                float* data = vertices + stride * v;
                data[0] = newPosition.x; data[1] = newPosition.y; data[2] = newPosition.z;
                if (attributeCount && wedges[wedgeOfTriangle[i]].area > 1e-8)
                    std::copy_n(wedgeAttributes.data() + static_cast<size_t>(wedgeOfTriangle[i]) * attributeCount, attributeCount, data + 3);
                if (locked[0] || locked[1]) lockedVertices[v] = 1;
            }
        }
        for (uint32_t index : movedPairs)
        {
            Pair& p = pairs[index];
            if (p.position0 == position0 || p.position0 == position1) p.position0 = newPosition;
            if (p.position1 == position0 || p.position1 == position1) p.position1 = newPosition;
        }
        endMovePositions();
        for (uint32_t tri : adjacent)
        {
            for (uint32_t k = 0; k < 3; ++k)
            {
                float3 p = position(indices[tri * 3 + k]);
                size_t hash = hashPosition(p);
                auto collect = [&](HashTable& table, bool first)
                {
                    for (uint32_t i = table.first(hash); i != HashTable::invalid; i = table.next(i))
                        if ((first ? pairs[i].position0 : pairs[i].position1) == p && pairHeap.contains(i))
                        { pairHeap.remove(i); reevaluatePairs.push_back(i); }
                };
                collect(pairHash0, true); collect(pairHash1, false);
            }
        }
        for (uint32_t tri : adjacent)
        {
            uint32_t material = static_cast<uint32_t>(materialIndices[tri]) & 0x00ffffffu;
            materialAreaDeltas[material] -= triQuadrics[tri].area;
            fixUpTriangle(tri);
            if (!removedTriangles[tri]) materialAreaDeltas[material] += triQuadrics[tri].area;
        }
        for (uint32_t tri : adjacent) for (uint32_t k = 0; k < 3; ++k) calcEdgeQuadric(tri * 3 + k);
        return static_cast<float>(error);
    }

    void MeshSimplifier::calcTriangleQuadric(uint32_t triangle)
    {
        assert(attributeCount == 0 || attributeWeights);
        const size_t stride = 3 + static_cast<size_t>(attributeCount);
        uint32_t a = indices[triangle * 3], b = indices[triangle * 3 + 1], c = indices[triangle * 3 + 2];
        auto attributes = [&](uint32_t v) { return std::span<const float>(vertices + stride * v + 3, attributeCount); };
        triQuadrics[triangle] = AttributeQuadric(double3(position(a)), double3(position(b)), double3(position(c)),
            attributes(a), attributes(b), attributes(c), std::span<const float>(attributeWeights, attributeCount));
    }

    void MeshSimplifier::calcEdgeQuadric(uint32_t corner)
    {
        const uint32_t triangle = corner / 3;
        edgeQuadricsValid[corner] = 0;
        if (removedTriangles[triangle]) return;
        auto next = [](uint32_t c) { return c - c % 3 + (c + 1) % 3; };
        uint32_t a = indices[corner], b = indices[next(corner)];
        float3 p0 = position(a), p1 = position(b);
        bool oppositePosition = false;
        for (uint32_t other = cornerHash.first(hashPosition(p1)); other != HashTable::invalid; other = cornerHash.next(other))
        {
            if (removedTriangles[other / 3]) continue;
            uint32_t x = indices[other], y = indices[next(other)];
            if (x == b && y == a && materialIndices[other / 3] == materialIndices[triangle]) return;
            if (position(x) == p1 && position(y) == p0) oppositePosition = true;
        }
        edgeQuadrics[corner] = EdgeQuadric(double3(p0), double3(p1), edgeWeight * (oppositePosition ? 0.5 : 1.0));
        edgeQuadricsValid[corner] = 1;
    }

    bool MeshSimplifier::willTriangleInvert(uint32_t triangle, float3 p0, float3 p1, float3 replacement) const
    {
        uint32_t moved = 3;
        for (uint32_t k = 0; k < 3; ++k)
        {
            float3 p = position(indices[triangle * 3 + k]);
            if (p == p0 || p == p1)
            {
                if (moved != 3) return false;
                moved = k;
            }
        }
        if (moved == 3) return false;
        float3 a = position(indices[triangle * 3 + moved]);
        float3 b = position(indices[triangle * 3 + (moved + 1) % 3]);
        float3 c = position(indices[triangle * 3 + (moved + 2) % 3]);
        return glm::dot(glm::cross(a - b, c - b), glm::cross(replacement - b, c - b)) < 0.0f;
    }

    void MeshSimplifier::setVertexIndex(uint32_t corner, uint32_t vertex)
    {
        uint32_t old = indices[corner];
        if (old == vertex) return;
        assert(old < vertexCount && vertexReferences[old] > 0);
        if (--vertexReferences[old] == 0)
        {
            vertHash.remove(hashPosition(position(old)), old);
            --remainingVertices;
        }
        indices[corner] = vertex;
        if (vertex != HashTable::invalid)
        {
            assert(vertex < vertexCount);
            if (vertexReferences[vertex]++ == 0)
            {
                vertHash.add(hashPosition(position(vertex)), vertex);
                ++remainingVertices;
            }
        }
    }

    void MeshSimplifier::removeTriangle(uint32_t triangle)
    {
        assert(!removedTriangles[triangle]);
        removedTriangles[triangle] = 1;
        --remainingTriangles;
        for (uint32_t k = 0; k < 3; ++k)
        {
            uint32_t corner = triangle * 3 + k;
            edgeQuadricsValid[corner] = 0;
            cornerHash.remove(hashPosition(position(indices[corner])), corner);
            setVertexIndex(corner, HashTable::invalid);
        }
    }

    void MeshSimplifier::removeDuplicateVertices(uint32_t corner)
    {
        uint32_t vertex = indices[corner];
        size_t stride = 3 + static_cast<size_t>(attributeCount);
        const float* data = vertices + stride * vertex;
        for (uint32_t other = vertHash.first(hashPosition(position(vertex))); other != HashTable::invalid; other = vertHash.next(other))
        {
            if (other == vertex) break;
            if (vertexReferences[other] && std::equal(data, data + stride, vertices + stride * other))
            {
                setVertexIndex(corner, other);
                return;
            }
        }
    }

    bool MeshSimplifier::isDuplicateTriangle(uint32_t triangle) const
    {
        uint32_t first = triangle * 3;
        for (uint32_t corner = cornerHash.first(hashPosition(position(indices[first]))); corner != HashTable::invalid; corner = cornerHash.next(corner))
        {
            if (corner == first) continue;
            uint32_t base = corner - corner % 3, k = corner % 3;
            if (indices[first] == indices[corner] &&
                indices[first + 1] == indices[base + (k + 1) % 3] &&
                indices[first + 2] == indices[base + (k + 2) % 3]) return true;
        }
        return false;
    }

    void MeshSimplifier::fixUpTriangle(uint32_t triangle)
    {
        assert(!removedTriangles[triangle]);
        float3 a = position(indices[triangle * 3]), b = position(indices[triangle * 3 + 1]), c = position(indices[triangle * 3 + 2]);
        if (a == b || b == c || c == a) { removeTriangle(triangle); return; }
        for (uint32_t k = 0; k < 3; ++k) removeDuplicateVertices(triangle * 3 + k);
        if (isDuplicateTriangle(triangle)) removeTriangle(triangle);
        else calcTriangleQuadric(triangle);
    }

    float MeshSimplifier::simplify(uint32_t targetNumVerts, uint32_t targetNumTris, float targetError,
        uint32_t limitNumVerts, uint32_t limitNumTris, float limitError)
    {
        assert(targetNumVerts >= limitNumVerts && targetNumTris >= limitNumTris && targetError <= limitError);
        assert(attributeCount == 0 || attributeWeights);
        pairs.clear();
        pairHash0.clear(triangleCount * 3, triangleCount * 3);
        pairHash1.clear(triangleCount * 3, triangleCount * 3);
        pairHeap = BinaryHeap{};
        reevaluatePairs.clear();
        materialAreaDeltas.clear();

        const size_t stride = 3 + static_cast<size_t>(attributeCount);
        std::vector<float> backup;
        int32_t backupMaterial = 0;
        double backupArea = -1.0, totalArea = 0.0;
        for (uint32_t tri = 0; tri < triangleCount; ++tri)
        {
            if (removedTriangles[tri]) continue;
            fixUpTriangle(tri);
            if (removedTriangles[tri]) continue;
            double area = triQuadrics[tri].area;
            totalArea += area;
            if (area > backupArea)
            {
                backupArea = area;
                backupMaterial = materialIndices[tri];
                backup.resize(3 * stride);
                for (uint32_t k = 0; k < 3; ++k)
                    std::copy_n(vertices + stride * indices[tri * 3 + k], stride, backup.data() + stride * k);
            }
        }
        for (uint32_t corner = 0; corner < triangleCount * 3; ++corner) calcEdgeQuadric(corner);

        for (uint32_t corner = 0; corner < triangleCount * 3; ++corner)
        {
            if (removedTriangles[corner / 3]) continue;
            uint32_t next = corner - corner % 3 + (corner + 1) % 3;
            Pair pair{position(indices[corner]), position(indices[next])};
            if (pair.position0 == pair.position1) continue;
            uint32_t index = static_cast<uint32_t>(pairs.size());
            if (addUniquePair(pair, index)) pairs.push_back(pair);
        }
        for (uint32_t i = 0; i < pairs.size(); ++i)
            pairHeap.set(i, evaluateMerge(pairs[i].position0, pairs[i].position1, false));

        float maxError = 0.0f;
        auto targetReached = [&] { return remainingVertices <= targetNumVerts && remainingTriangles <= targetNumTris && maxError >= targetError; };
        auto limitReached = [&] { return remainingVertices <= limitNumVerts || remainingTriangles <= limitNumTris || maxError >= limitError; };
        while (!pairHeap.empty())
        {
            uint32_t index = pairHeap.top();
            if (pairHeap.value(index) > limitError) break;
            pairHeap.remove(index);
            Pair pair = pairs[index];
            pairHash0.remove(hashPosition(pair.position0), index);
            pairHash1.remove(hashPosition(pair.position1), index);
            maxError = std::max(maxError, evaluateMerge(pair.position0, pair.position1, true));
            if (targetReached() || limitReached()) break;
            for (uint32_t affected : reevaluatePairs)
                pairHeap.set(affected, evaluateMerge(pairs[affected].position0, pairs[affected].position1, false));
            reevaluatePairs.clear();
        }

        for (uint32_t tri = 0; tri < triangleCount && !targetReached() && !limitReached(); ++tri)
        {
            if (removedTriangles[tri]) continue;
            bool touchesLocked = lockedVertices[indices[tri * 3]] || lockedVertices[indices[tri * 3 + 1]] || lockedVertices[indices[tri * 3 + 2]];
            if (touchesLocked) continue;
            materialAreaDeltas[static_cast<uint32_t>(materialIndices[tri]) & 0x00ffffffu] -= triQuadrics[tri].area;
            removeTriangle(tri);
        }
        if (!backup.empty() && (remainingTriangles == 0 || remainingVertices < 3))
        {
            std::copy(backup.begin(), backup.end(), vertices);
            std::fill(vertexReferences.begin(), vertexReferences.end(), 0);
            std::fill(removedTriangles.begin(), removedTriangles.end(), 1);
            for (uint32_t k = 0; k < 3; ++k) { indices[k] = k; vertexReferences[k] = 1; }
            materialIndices[0] = backupMaterial;
            removedTriangles[0] = 0;
            remainingVertices = 3; remainingTriangles = 1;
            vertHash.clear(vertexCount, vertexCount);
            cornerHash.clear(triangleCount * 3, triangleCount * 3);
            for (uint32_t k = 0; k < 3; ++k)
            {
                vertHash.add(hashPosition(position(k)), k);
                cornerHash.add(hashPosition(position(k)), k);
            }
            calcTriangleQuadric(0);
            for (uint32_t k = 0; k < 3; ++k) calcEdgeQuadric(k);
            maxError = std::max(maxError, static_cast<float>(std::max(0.0, totalArea - backupArea)));
        }
        return maxError;
    }

    void MeshSimplifier::compact()
    {
        std::vector<uint32_t> remap(vertexCount, HashTable::invalid);
        const size_t stride = 3 + static_cast<size_t>(attributeCount);
        uint32_t outputVertex = 0;
        compactedSourceVertices.clear();
        compactedSourceVertices.reserve(remainingVertices);
        for (uint32_t i = 0; i < vertexCount; ++i)
        {
            if (vertexReferences[i] == 0) continue;
            remap[i] = outputVertex;
            compactedSourceVertices.push_back(i);
            if (i != outputVertex)
                std::copy_n(vertices + static_cast<size_t>(i) * stride, stride,
                    vertices + static_cast<size_t>(outputVertex) * stride);
            ++outputVertex;
        }
        uint32_t outputTriangle = 0;
        for (uint32_t i = 0; i < triangleCount; ++i)
        {
            if (removedTriangles[i]) continue;
            for (uint32_t k = 0; k < 3; ++k)
                indices[outputTriangle * 3 + k] = remap[indices[i * 3 + k]];
            materialIndices[outputTriangle++] = materialIndices[i];
        }
        assert(outputVertex == remainingVertices && outputTriangle == remainingTriangles);
    }
}
