#pragma once
#include <RenderBase/GpuResource/RangeTable.h>

#include <Core/Common/RefCounted.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>
#include <RHI/BindGroup.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace hyp
{
    class RenderBackend;

    struct SplineBakedSegment
    {
        float startDistance;
        float length;
        uint32_t sampleBase;
        uint32_t sampleCount;
    };

    struct SplineBakedSample
    {
        float3 position;
        float distance;
        Quaternion rotation;
        // 截面在样条标架的右向和上向上的缩放
        float2 sectionScale;
    };

    struct SplineBakedData
    {
        std::vector<SplineBakedSegment> segments;
        std::vector<SplineBakedSample> samples;
        float totalLength = 0.0f;
    };

    inline constexpr uint32_t kSplineIntervalWordCount = 2;

    uint32_t getSplineBakedWordCount(const SplineBakedData& baked) noexcept;

    // 排布必须跟 SplineMesh.slang 里的 evaluateSplineSlice 一致, baseOffset 是这段数据在整张表里的起始偏移
    std::vector<float4> packSplineBakedData(const SplineBakedData& baked, uint32_t baseOffset);

    // 排布必须跟 SplineMesh.slang 里的 loadSplineInterval 一致, 每个区间 kSplineIntervalWordCount 个 float4,
    // intervals 的 x/y 是区间的起点/终点距离
    std::vector<float4> packSplineIntervals(std::span<const float2> intervals, uint32_t headerBase, uint32_t forwardAxis, float axisMin, float axisMax);

    // 单个只读 float4 buffer, 样条的烘焙数据和区间记录都按 float4 为单位排布在里面。
    // 样条网格的顶点布局绑定组由本类持有: 其中的 InstanceData、索引缓冲和 MeshInstanceData 是 SceneProxy 的缓冲, 创建时传入。
    class SplineManager
    {
    public:
        SplineManager(
            RenderBackend& renderBackend,
            uint32_t wordCapacity,
            std::span<const rhi::Buffer* const> sceneBuffers);

        ~SplineManager();

        SplineManager(const SplineManager&) = delete;
        SplineManager& operator=(const SplineManager&) = delete;

        // 返回起始偏移(以 float4 为单位), 找不到足够大的连续空闲区间返回 nullopt
        std::optional<uint32_t> allocate(uint32_t wordCount);

        // 同时丢弃这段区间上还没 flush 的上传
        void free(uint32_t offset, uint32_t wordCount) noexcept;

        // 同一个 offset 上还没 flush 的旧上传会被替换
        void queueUpload(uint32_t offset, std::vector<float4>&& words);

        void prepare(rhi::CommandList& cmdList);

        bool hasPendingUploads() const noexcept
        {
            return mTable.hasPendingUploads();
        }

        const rhi::Buffer& getBuffer() const noexcept
        {
            return *mTable.getBuffer();
        }

        const rhi::BindGroup& getBindGroup() const noexcept
        {
            return *mBindGroup;
        }

        // 样条网格的顶点布局绑定组里的全部缓冲条目: InstanceData、索引、MeshInstanceData、样条数据
        std::vector<const rhi::Buffer*> getBuffers(
            std::span<const rhi::Buffer* const> sceneBuffers) const;

    private:
        RenderBackend& mRenderBackend;
        TRangeTable<float4> mTable;
        TRefCountPtr<rhi::BindGroup> mBindGroup;
    };
}
