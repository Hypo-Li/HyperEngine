#include <Renderer/SplineManager.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderBackend.h>

#include <bit>

namespace hyp
{
    namespace
    {
        constexpr uint32_t kSplineSampleWordCount = 3;

        float asFloat(uint32_t value)
        {
            return std::bit_cast<float>(value);
        }
    }

    uint32_t getSplineBakedWordCount(const SplineBakedData& baked) noexcept
    {
        return 1 + static_cast<uint32_t>(baked.segments.size()) + static_cast<uint32_t>(baked.samples.size()) * kSplineSampleWordCount;
    }

    std::vector<float4> packSplineBakedData(const SplineBakedData& baked, uint32_t baseOffset)
    {
        const uint32_t segmentCount = static_cast<uint32_t>(baked.segments.size());
        const uint32_t segmentBase = baseOffset + 1;
        const uint32_t sampleBase = segmentBase + segmentCount;

        std::vector<float4> words;
        words.reserve(getSplineBakedWordCount(baked));

        words.emplace_back(asFloat(segmentBase), asFloat(segmentCount), baked.totalLength, 0.0f);

        for (const SplineBakedSegment& segment : baked.segments)
        {
            words.emplace_back(segment.startDistance, segment.length, asFloat(sampleBase + segment.sampleBase * kSplineSampleWordCount), asFloat(segment.sampleCount));
        }

        for (const SplineBakedSample& sample : baked.samples)
        {
            words.emplace_back(sample.position.x, sample.position.y, sample.position.z, sample.distance);
            words.emplace_back(sample.rotation.x, sample.rotation.y, sample.rotation.z, sample.rotation.w);
            words.emplace_back(sample.sectionScale.x, sample.sectionScale.y, 0.0f, 0.0f);
        }

        return words;
    }

    std::vector<float4> packSplineIntervals(std::span<const float2> intervals, uint32_t headerBase, uint32_t forwardAxis, float axisMin, float axisMax)
    {
        std::vector<float4> words;
        words.reserve(intervals.size() * kSplineIntervalWordCount);

        for (const float2& interval : intervals)
        {
            words.emplace_back(asFloat(headerBase), interval.x, interval.y, asFloat(forwardAxis));
            words.emplace_back(axisMin, axisMax, 0.0f, 0.0f);
        }

        return words;
    }

    SplineManager::SplineManager(
        RenderBackend& renderBackend,
        uint32_t wordCapacity,
        std::span<const rhi::Buffer* const> sceneBuffers) :
        mRenderBackend(renderBackend),
        mTable(renderBackend, wordCapacity, "SplineManager.Buffer")
    {
        mBindGroup = renderBackend.getDevice().createBindGroup(
            *RendererContext::createSplineBindGroupLayout(renderBackend.getBindGroupLayoutCache())
        );
        RendererContext::writeVertexLayoutBuffers(*mBindGroup, getBuffers(sceneBuffers));
    }

    // 场景可能在运行中途被销毁, GPU 上可能还有飞行中的渲染指令在读这个绑定组, 延迟 kMaxFramesInFlight 帧再真正销毁
    SplineManager::~SplineManager()
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [bindGroup = std::move(mBindGroup)]() mutable
            {
                bindGroup = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    std::vector<const rhi::Buffer*> SplineManager::getBuffers(
        std::span<const rhi::Buffer* const> sceneBuffers) const
    {
        const rhi::Buffer* const layoutBuffers[] = { mTable.getBuffer() };
        return RendererContext::makeVertexLayoutBuffers(sceneBuffers, layoutBuffers);
    }

    std::optional<uint32_t> SplineManager::allocate(uint32_t wordCount)
    {
        return mTable.allocate(wordCount);
    }

    void SplineManager::free(uint32_t offset, uint32_t wordCount) noexcept
    {
        mTable.free(offset, wordCount);
    }

    void SplineManager::queueUpload(uint32_t offset, std::vector<float4>&& words)
    {
        mTable.queueUpload(offset, std::move(words));
    }

    void SplineManager::prepare(rhi::CommandList& cmdList)
    {
        mTable.prepare(cmdList);
    }
}
