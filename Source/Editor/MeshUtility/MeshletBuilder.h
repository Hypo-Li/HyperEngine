#pragma once
#include <Core/Math/Sphere.h>
#include <Renderer/VirtualGeometry/VirtualGeometryFormat.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <thread>
#include <vector>

namespace hyp::ed
{
    constexpr uint32_t kInvalidGroupIndex = ~0u;

    template <typename F>
    void parallelFor(size_t count, F&& fn)
    {
        if (count < 2)
        {
            for (size_t i = 0; i < count; ++i)
                fn(i);
            return;
        }

        const size_t workerCount = std::min<size_t>({ count, std::max<size_t>(1, std::thread::hardware_concurrency()), 32 });
        std::atomic<size_t> nextIndex{ 0 };
        std::vector<std::thread> workers;
        workers.reserve(workerCount);
        for (size_t w = 0; w < workerCount; ++w)
        {
            workers.emplace_back([&]()
            {
                for (;;)
                {
                    const size_t index = nextIndex.fetch_add(1, std::memory_order_relaxed);
                    if (index >= count)
                        break;
                    fn(index);
                }
            });
        }
        for (std::thread& worker : workers)
            worker.join();
    }

    struct MeshletBuildInput
    {
        std::span<const float3> positions;
        std::span<const float3> normals;
        std::span<const float4> tangents;
        std::span<const float4> colors;
        std::array<std::span<const float2>, vg::kMaxTexCoordCount> texCoords;
        std::span<const uint32_t> indices;
        std::span<const uint32_t> triangleMaterialSlots;
    };

    struct MeshletVertexData
    {
        std::vector<float3> positions;
        std::vector<float3> normals;
        std::vector<float4> tangents;
        std::vector<float4> colors;
        std::array<std::vector<float2>, vg::kMaxTexCoordCount> texCoords;
        std::vector<uint32_t> materialSlots;
        // 原始位置相同的顶点共用同一个编号, 简化新建的顶点沿用其来源顶点的编号。
        // 简化可能移动顶点, 因此该编号对应的原始位置不一定是顶点的当前位置。
        std::vector<uint32_t> positionIds;
    };

    struct MeshletMaterialRange
    {
        uint8_t triangleStart = 0;
        uint8_t triangleCount = 0;
        uint32_t materialSlot = 0;
    };

    static_assert(vg::kMaxMeshletTriangles <= UINT8_MAX);

    struct Meshlet
    {
        std::vector<uint32_t> vertexIds;
        std::vector<uint8_t> triangleIndices;
        std::vector<uint8_t> externalEdges;
        std::vector<MeshletMaterialRange> materialRanges;
        Spheref sphereBounds{ float3(0.0f), 0.0f };
        Spheref lodBounds{ float3(0.0f), 0.0f };
        float lodError = 0.0f;
        uint32_t generatingGroup = kInvalidGroupIndex;
        uint32_t group = kInvalidGroupIndex;
        uint32_t level = 0;

        uint32_t getTriangleCount() const noexcept
        {
            return static_cast<uint32_t>(triangleIndices.size() / 3);
        }
    };

    struct MeshletGroup
    {
        Spheref lodBounds;
        float parentLodError = 0.0f;
        uint32_t level = 0;
        std::vector<uint32_t> meshlets;
    };

    struct MeshletDAG
    {
        MeshletVertexData vertices;
        // 顶点数组初始化后的数量，包含接缝拆分副本，不含简化时追加的顶点。
        uint32_t initialVertexCount = 0;
        std::vector<Meshlet> meshlets;
        std::vector<MeshletGroup> groups;
        uint32_t levelCount = 0;
    };

    MeshletDAG buildMeshletDAG(const MeshletBuildInput& input);

}
