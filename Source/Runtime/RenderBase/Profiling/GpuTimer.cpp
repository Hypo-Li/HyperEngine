#include <RenderBase/Profiling/GpuTimer.h>

#include <algorithm>

namespace hyp
{
    GpuTimer::GpuTimer(const rhi::Device& device) :
        mDevice(device),
        mTimestampInfo(device.getTimestampInfo())
    {
        rhi::QueryPoolDesc poolDesc;
        poolDesc.type = rhi::QueryType::Timestamp;
        poolDesc.count = kMaxMarks;

        rhi::BufferDesc resolveDesc;
        resolveDesc.size = kMaxMarks * sizeof(uint64_t);
        resolveDesc.usage = rhi::BufferUsage::Query_Resolve | rhi::BufferUsage::Transfer_Src;

        rhi::BufferDesc readbackDesc;
        readbackDesc.size = resolveDesc.size;
        readbackDesc.usage = rhi::BufferUsage::Transfer_Dst;

        for (Slot& slot : mSlots)
        {
            slot.pool = device.createQueryPool(poolDesc);
            slot.resolveBuffer = device.createBuffer(resolveDesc, rhi::MemoryType::Gpu_Only);
            slot.readbackBuffer = device.createBuffer(readbackDesc, rhi::MemoryType::Gpu_To_Cpu);
            slot.names.reserve(kMaxMarks);
        }
    }

    void GpuTimer::beginFrame(rhi::CommandList& commandList, uint32_t flightIndex, uint32_t frameIndex)
    {
        Slot& slot = mSlots[flightIndex];
        slot.names.clear();
        slot.frameIndex = frameIndex;
        slot.pending = true;
        mActive = &slot;

        commandList.resetQueries(slot.pool.get(), 0, kMaxMarks);
        writeMark(commandList, slot, "Frame Setup"_hs);
    }

    void GpuTimer::mark(rhi::CommandList& commandList, HString name)
    {
        if (!mActive || mActive->names.size() + 1 >= kMaxMarks)
            return;

        writeMark(commandList, *mActive, name);
    }

    void GpuTimer::endFrame(rhi::CommandList& commandList)
    {
        if (!mActive)
            return;

        Slot& slot = *mActive;
        mActive = nullptr;

        const uint32_t queryCount = static_cast<uint32_t>(slot.names.size()) + 1;
        commandList.writeTimestamp(slot.pool.get(), queryCount - 1);

        rhi::BufferBarrier beforeResolve{ slot.resolveBuffer.get(), 0, rhi::kWholeBuffer, slot.resolveState, rhi::ResourceState::Transfer_Dst };
        commandList.insertBarriers({ &beforeResolve, 1 });

        commandList.resolveQueries(slot.pool.get(), 0, queryCount, slot.resolveBuffer.get(), 0);

        rhi::BufferBarrier beforeCopy[] = {
            { slot.resolveBuffer.get(), 0, rhi::kWholeBuffer, rhi::ResourceState::Transfer_Dst, rhi::ResourceState::Transfer_Src },
            { slot.readbackBuffer.get(), 0, rhi::kWholeBuffer, slot.readbackState, rhi::ResourceState::Transfer_Dst },
        };
        commandList.insertBarriers(beforeCopy);

        rhi::BufferCopyRegion region;
        region.srcOffset = 0;
        region.dstOffset = 0;
        region.size = queryCount * sizeof(uint64_t);
        commandList.copyBuffer(slot.resolveBuffer.get(), slot.readbackBuffer.get(), { &region, 1 });

        rhi::BufferBarrier forHost{ slot.readbackBuffer.get(), 0, rhi::kWholeBuffer, rhi::ResourceState::Transfer_Dst, rhi::ResourceState::Readback };
        commandList.insertBarriers({ &forHost, 1 });

        slot.resolveState = rhi::ResourceState::Transfer_Src;
        slot.readbackState = rhi::ResourceState::Readback;
    }

    bool GpuTimer::collect(uint32_t flightIndex, GpuFrameTiming& outTiming)
    {
        Slot& slot = mSlots[flightIndex];
        if (!slot.pending)
            return false;
        slot.pending = false;

        const auto* ticks = static_cast<const uint64_t*>(slot.readbackBuffer->map());
        if (!ticks)
            return false;

        const uint64_t mask = mTimestampInfo.validBits >= 64 ? ~0ull : (1ull << mTimestampInfo.validBits) - 1ull;
        const double msPerTick = mTimestampInfo.periodNs * 1e-6;
        const size_t passCount = slot.names.size();

        outTiming.frameIndex = slot.frameIndex;
        outTiming.totalMs = static_cast<float>(((ticks[passCount] - ticks[0]) & mask) * msPerTick);
        outTiming.beginSeconds = estimateBeginSeconds(slot, ticks[0], outTiming.totalMs);
        outTiming.passes.clear();
        outTiming.passes.reserve(passCount);
        for (size_t i = 0; i < passCount; ++i)
            outTiming.passes.push_back(GpuPassTiming{ slot.names[i], static_cast<float>(((ticks[i + 1] - ticks[i]) & mask) * msPerTick) });

        slot.readbackBuffer->unmap();
        return true;
    }

    double GpuTimer::estimateBeginSeconds(const Slot& slot, uint64_t firstTicks, double totalMs)
    {
        const uint64_t mask = mTimestampInfo.validBits >= 64 ? ~0ull : (1ull << mTimestampInfo.validBits) - 1ull;

        double beginSeconds = 0.0;
        uint64_t calibratedTicks = 0;
        double calibratedSeconds = 0.0;
        if (mDevice.calibrateTimestamps(calibratedTicks, calibratedSeconds))
        {
            const uint64_t forward = (firstTicks - calibratedTicks) & mask;
            const double deltaTicks = forward > (mask >> 1)
                ? -static_cast<double>((calibratedTicks - firstTicks) & mask)
                : static_cast<double>(forward);
            beginSeconds = calibratedSeconds + deltaTicks * mTimestampInfo.periodNs * 1e-9;
        }
        else
        {
            beginSeconds = std::max(slot.submitSeconds, mPreviousEndSeconds);
        }

        mPreviousEndSeconds = beginSeconds + totalMs * 1e-3;
        return beginSeconds;
    }

    void GpuTimer::writeMark(rhi::CommandList& commandList, Slot& slot, HString name)
    {
        commandList.writeTimestamp(slot.pool.get(), static_cast<uint32_t>(slot.names.size()));
        slot.names.push_back(name);
    }
}
