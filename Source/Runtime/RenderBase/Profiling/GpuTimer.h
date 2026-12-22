#pragma once
#include <RenderBase/Profiling/FrameTiming.h>
#include <RenderBase/RenderBaseDefines.h>

#include <RHI/Device.h>

#include <array>
#include <vector>

namespace hyp
{
    class GpuTimer
    {
    public:
        explicit GpuTimer(const rhi::Device& device);

        void beginFrame(rhi::CommandList& commandList, uint32_t flightIndex, uint32_t frameIndex);

        void mark(rhi::CommandList& commandList, HString name);

        void endFrame(rhi::CommandList& commandList);

        void setSubmitTime(uint32_t flightIndex, double submitSeconds) noexcept
        {
            mSlots[flightIndex].submitSeconds = submitSeconds;
        }

        bool collect(uint32_t flightIndex, GpuFrameTiming& outTiming);

    private:
        static constexpr uint32_t kMaxMarks = 512;

        struct Slot
        {
            TRefCountPtr<rhi::QueryPool> pool;
            TRefCountPtr<rhi::Buffer> resolveBuffer;
            TRefCountPtr<rhi::Buffer> readbackBuffer;
            rhi::ResourceState resolveState = rhi::ResourceState::None;
            rhi::ResourceState readbackState = rhi::ResourceState::None;
            std::vector<HString> names;
            double submitSeconds = 0.0;
            uint32_t frameIndex = 0;
            bool pending = false;
        };

        void writeMark(rhi::CommandList& commandList, Slot& slot, HString name);

        double estimateBeginSeconds(const Slot& slot, uint64_t firstTicks, double totalMs);

        const rhi::Device& mDevice;
        rhi::TimestampInfo mTimestampInfo;
        double mPreviousEndSeconds = 0.0;
        std::array<Slot, kMaxFramesInFlight> mSlots;
        Slot* mActive = nullptr;
    };
}
