#pragma once

#include "Quadric.h"
#include <Core/Math/Vector.h>
#include <cstdint>
#include <limits>
#include <span>
#include <unordered_map>
#include <vector>

namespace hyp::ed
{
    class HashTable
    {
    public:
        static constexpr uint32_t invalid = std::numeric_limits<uint32_t>::max();
        explicit HashTable(size_t bucketCount = 1);
        void clear(size_t bucketCount, size_t itemCount);
        void add(size_t hash, uint32_t index);
        void remove(size_t hash, uint32_t index);
        uint32_t first(size_t hash) const;
        uint32_t next(uint32_t index) const;
    private:
        std::vector<uint32_t> buckets;
        std::vector<uint32_t> links;
    };

    class BinaryHeap
    {
    public:
        void set(uint32_t index, double value);
        void remove(uint32_t index);
        bool empty() const { return heap.empty(); }
        bool contains(uint32_t index) const { return index < positions.size() && positions[index] != HashTable::invalid; }
        uint32_t top() const { return heap.front(); }
        double value(uint32_t index) const { return values[index]; }
    private:
        bool less(uint32_t a, uint32_t b) const;
        void swapEntries(size_t a, size_t b);
        void siftUp(size_t position);
        void siftDown(size_t position);
        std::vector<uint32_t> heap;
        std::vector<uint32_t> positions;
        std::vector<double> values;
    };

    class DisjointSet
    {
    public:
        uint32_t add();
        void clear() { parent.clear(); }
        uint32_t find(uint32_t index);
        void unite(uint32_t a, uint32_t b);
    private:
        std::vector<uint32_t> parent;
    };

    struct EdgeHash
    {
        static size_t hash(float3 start, float3 end);
    };

    class Adjacency
    {
    public:
        Adjacency(std::span<const float3> positions, std::span<const uint32_t> indices);
        std::span<const uint32_t> adjacent(uint32_t corner) const;
    private:
        std::vector<uint32_t> offsets;
        std::vector<uint32_t> corners;
    };

    class MeshSimplifier
    {
    public:
        MeshSimplifier(float* vertices, uint32_t vertexCount, uint32_t* indices,
            uint32_t indexCount, int32_t* materialIndices, uint32_t attributeCount);

        void setAttributeWeights(const float* weights) { attributeWeights = weights; }
        void setEdgeWeight(float weight) { edgeWeight = weight; }
        void setMaxEdgeLengthFactor(float factor) { maxEdgeLengthFactor = factor; }
        void setCorrectAttributes(void (*function)(float*)) { correctAttributes = function; }
        void lockPosition(const float3& position);
        float simplify(uint32_t targetNumVerts, uint32_t targetNumTris, float targetError,
            uint32_t limitNumVerts, uint32_t limitNumTris, float limitError);
        void compact();
        uint32_t getRemainingVertexCount() const { return remainingVertices; }
        uint32_t getRemainingTriangleCount() const { return remainingTriangles; }
        std::span<const uint32_t> getCompactedSourceVertices() const { return compactedSourceVertices; }

        int32_t degreeLimit = 24;
        float degreePenalty = 0.5f;
        float lockPenalty = 1e8f;
        float inversionPenalty = 100.0f;

    private:
        float3 position(uint32_t vertex) const;
        void calcTriangleQuadric(uint32_t triangle);
        void calcEdgeQuadric(uint32_t corner);
        bool willTriangleInvert(uint32_t triangle, float3 p0, float3 p1, float3 newPosition) const;
        void removeTriangle(uint32_t triangle);
        void fixUpTriangle(uint32_t triangle);
        bool isDuplicateTriangle(uint32_t triangle) const;
        void setVertexIndex(uint32_t corner, uint32_t vertex);
        void removeDuplicateVertices(uint32_t corner);
        struct Pair { float3 position0; float3 position1; };
        bool addUniquePair(Pair& pair, uint32_t index);
        void beginMovePosition(float3 position);
        void endMovePositions();
        float evaluateMerge(const float3& position0, const float3& position1, bool moveVertices);
        float* vertices;
        uint32_t* indices;
        int32_t* materialIndices;
        uint32_t vertexCount;
        uint32_t triangleCount;
        uint32_t attributeCount;
        uint32_t remainingVertices;
        uint32_t remainingTriangles;
        const float* attributeWeights = nullptr;
        float edgeWeight = 8.0f;
        float maxEdgeLengthFactor = 0.0f;
        void (*correctAttributes)(float*) = nullptr;
        std::vector<uint32_t> vertexReferences;
        std::vector<uint8_t> removedTriangles;
        std::vector<uint8_t> lockedVertices;
        std::vector<Pair> pairs;
        HashTable vertHash;
        HashTable cornerHash;
        HashTable pairHash0;
        HashTable pairHash1;
        BinaryHeap pairHeap;
        std::vector<AttributeQuadric> triQuadrics;
        std::vector<EdgeQuadric> edgeQuadrics;
        std::vector<uint8_t> edgeQuadricsValid;
        std::vector<float> wedgeAttributes;
        DisjointSet wedgeDisjointSet;
        std::vector<uint32_t> movedVertices;
        std::vector<uint32_t> movedCorners;
        std::vector<uint32_t> movedPairs;
        std::vector<uint32_t> reevaluatePairs;
        std::vector<uint32_t> compactedSourceVertices;
        struct WedgeVertex { uint32_t vertex; uint32_t adjacentIndex; };
        struct RootWedgePair { uint32_t root; uint32_t wedge; };
        std::vector<uint32_t> scratchAdjacent;
        std::vector<WedgeVertex> scratchWedgeVertices[2];
        std::vector<AttributeQuadric> scratchWedges;
        std::vector<uint32_t> scratchWedgeOfTriangle;
        std::vector<RootWedgePair> scratchRootToWedge;
        std::unordered_map<uint32_t, double> materialAreaDeltas;
    };
}
