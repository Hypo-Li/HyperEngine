#include "Profiler.h"

#include <Core/Common/Timer.h>
#include <Core/Object/GarbageCollector.h>
#include <Core/Reflection/Reflection.h>
#include <Engine/Engine.h>
#include <Engine/Rendering/RenderSystem.h>
#include <HypImGui/IconsMaterialSymbols.h>
#include <RenderBase/FrameContext.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>
#include <future>
#include <string>

namespace hyp::ed
{
    namespace
    {
        constexpr double kSampleIntervalSeconds = 0.5;
        constexpr double kTimingSampleIntervalSeconds = 0.1;

        constexpr ImU32 kWorkColor = IM_COL32(70, 140, 220, 255);
        constexpr ImU32 kRecordColor = IM_COL32(110, 170, 235, 255);
        constexpr ImU32 kIdleColor = IM_COL32(110, 110, 110, 255);
        constexpr ImU32 kGpuColor = IM_COL32(90, 190, 120, 255);
        constexpr ImU32 kIdleGpuColor = IM_COL32(160, 160, 160, 255);
        constexpr ImU32 kIdleSwapchainColor = IM_COL32(130, 130, 130, 255);
        constexpr ImU32 kIdleCommandsColor = IM_COL32(100, 100, 100, 255);
        constexpr ImU32 kLogicPhaseColors[] = {
            IM_COL32(150, 120, 220, 255),
            IM_COL32(70, 140, 220, 255),
            IM_COL32(60, 180, 170, 255),
            IM_COL32(190, 120, 200, 255),
            IM_COL32(220, 120, 150, 255),
        };
        constexpr ImU32 kTimelineBackground = IM_COL32(24, 24, 28, 255);
        constexpr ImU32 kTimelineLane = IM_COL32(38, 38, 44, 255);

        constexpr double kUtilizationWindowSeconds = 1.0;
        constexpr float kMinLabelPixels = 16.0f;
        constexpr double kDerivedIntervalSeconds = 0.1;
        constexpr double kFpsIntervalSeconds = 1.0;
        constexpr size_t kMinFramesForLow1 = 100;
        constexpr size_t kMinFramesForLow01 = 1000;

        double toMegabytes(uint64_t bytes)
        {
            return static_cast<double>(bytes) / (1024.0 * 1024.0);
        }

        struct HostVisibleTotals
        {
            uint64_t blockBytes = 0;
            uint64_t allocationBytes = 0;
        };

        HostVisibleTotals getHostVisibleTotals(const rhi::DeviceMemoryStats& memory)
        {
            HostVisibleTotals totals;
            for (const rhi::MemoryTypeStats& type : memory.types)
            {
                if (!type.hostVisible)
                    continue;
                totals.blockBytes += type.blockBytes;
                totals.allocationBytes += type.allocationBytes;
            }
            return totals;
        }

        constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp;

        ImU32 frameColor(uint32_t frameIndex)
        {
            const float hue = static_cast<float>(std::fmod(static_cast<double>(frameIndex) * 0.6180339887498949, 1.0));
            float red = 0.0f;
            float green = 0.0f;
            float blue = 0.0f;
            ImGui::ColorConvertHSVtoRGB(hue, 0.6f, 0.78f, red, green, blue);
            return ImGui::GetColorU32(ImVec4(red, green, blue, 1.0f));
        }

        double blockedInsideFrameMs(const LogicThreadFrameTiming& frame)
        {
            const double frameEnd = frame.beginSeconds + frame.tickMs * 1e-3;
            double blockedSeconds = 0.0;
            for (const TimeSpan& span : frame.blockedSpans)
            {
                const double begin = std::max(span.beginSeconds, frame.beginSeconds);
                const double end = std::min(span.beginSeconds + span.durationMs * 1e-3, frameEnd);
                blockedSeconds += std::max(end - begin, 0.0);
            }
            return blockedSeconds * 1e3;
        }
    }

    void Profiler::State::record(RenderProfileSnapshot newSnapshot, const ProcessMemoryInfo& newProcess)
    {
        requestInFlight = false;
        hasSample = true;
        snapshot = std::move(newSnapshot);
        process = newProcess;

        privateMB[head] = static_cast<float>(toMegabytes(process.privateBytes));
        hostVisibleMB[head] = static_cast<float>(toMegabytes(getHostVisibleTotals(snapshot.deviceMemory).blockBytes));
        stagingMB[head] = static_cast<float>(toMegabytes(static_cast<uint64_t>(snapshot.staging.pageCount) * snapshot.staging.pageSize));
        head = (head + 1) % kHistoryLength;
        count = std::min(count + 1, kHistoryLength);
    }

    void Profiler::State::clearHistory() noexcept
    {
        head = 0;
        count = 0;
    }

    void Profiler::TimingSeries::push(float value) noexcept
    {
        values[head] = value;
        head = (head + 1) % kHistoryLength;
        count = std::min(count + 1, kHistoryLength);
    }

    void Profiler::TimingState::pushLogic(const LogicThreadFrameTiming& timing)
    {
        if (frozen)
            return;

        hasLogic = true;
        logicMs.push(std::max(timing.tickMs - static_cast<float>(blockedInsideFrameMs(timing)), 0.0f));
        intervalMs.push(timing.intervalMs);
        logicFrames.push_back(timing);
        trim();
    }

    void Profiler::TimingState::consume(RenderTimingSnapshot& timing)
    {
        constexpr float kSmoothing = 0.1f;
        constexpr uint32_t kStaleFrames = 240;

        gpuSupported = timing.gpuSupported;
        if (frozen)
            return;

        for (const RenderThreadFrameTiming& frame : timing.renderThreadFrames)
        {
            hasRenderThread = true;
            renderMs.push(std::max(frame.frameMs - frame.waitFenceMs - frame.waitAcquireMs - frame.waitPresentMs - frame.waitCommandsMs, 0.0f));
            renderThreadFrames.push_back(frame);
            std::unordered_map<std::string, float> merged;
            for (const CpuPassTiming& pass : frame.passes)
                merged[std::string(pass.name.toStringView())] += pass.ms;
            for (const auto& [name, ms] : merged)
            {
                auto [it, inserted] = passIndex.try_emplace(name, passes.size());
                if (inserted) { passes.emplace_back(); passes.back().name = name; }
                PassStat& stat = passes[it->second];
                stat.cpuAverageMs = stat.hasCpuAverage ? stat.cpuAverageMs + (ms - stat.cpuAverageMs) * kSmoothing : ms;
                stat.hasCpuAverage = true;
                stat.lastSeen = gpuFrameCounter;
            }
        }

        for (const GpuFrameTiming& frame : timing.gpuFrames)
        {
            gpuFrames.push_back(GpuBlock{ frame.frameIndex, frame.beginSeconds, frame.totalMs, frame.passes });
            hasGpu = true;
            gpuMs.push(frame.totalMs);
            ++gpuFrameCounter;

            std::unordered_map<std::string, float> merged;
            for (const GpuPassTiming& pass : frame.passes)
                merged[std::string(pass.name.toStringView())] += pass.ms;

            for (const auto& [name, ms] : merged)
            {
                auto [it, inserted] = passIndex.try_emplace(name, passes.size());
                if (inserted) { passes.emplace_back(); passes.back().name = name; }
                PassStat& stat = passes[it->second];
                stat.averageMs = stat.hasGpuAverage ? stat.averageMs + (ms - stat.averageMs) * kSmoothing : ms;
                stat.hasGpuAverage = true;
                stat.lastSeen = gpuFrameCounter;
            }
        }

        if (!timing.gpuFrames.empty() && std::any_of(passes.begin(), passes.end(), [&](const PassStat& stat) { return gpuFrameCounter - stat.lastSeen > kStaleFrames; }))
        {
            std::erase_if(passes, [&](const PassStat& stat) { return gpuFrameCounter - stat.lastSeen > kStaleFrames; });
            passIndex.clear();
            for (size_t i = 0; i < passes.size(); ++i)
                passIndex.emplace(passes[i].name, i);
        }

        timing.renderThreadFrames.clear();
        timing.gpuFrames.clear();
        trim();
    }

    void Profiler::TimingState::trim()
    {
        constexpr double kRetainSeconds = 10.0;

        double latest = 0.0;
        if (!logicFrames.empty())
            latest = std::max(latest, logicFrames.back().beginSeconds + logicFrames.back().tickMs * 1e-3);
        if (!renderThreadFrames.empty())
            latest = std::max(latest, renderThreadFrames.back().beginSeconds + renderThreadFrames.back().frameMs * 1e-3);
        if (!gpuFrames.empty())
            latest = std::max(latest, gpuFrames.back().beginSeconds + gpuFrames.back().totalMs * 1e-3);

        const double cutoff = latest - kRetainSeconds;
        while (!logicFrames.empty() && logicFrames.front().beginSeconds < cutoff)
            logicFrames.pop_front();
        while (!renderThreadFrames.empty() && renderThreadFrames.front().beginSeconds < cutoff)
            renderThreadFrames.pop_front();
        while (!gpuFrames.empty() && gpuFrames.front().beginSeconds < cutoff)
            gpuFrames.pop_front();
    }

    void Profiler::TimingState::refreshDerived(std::optional<uint32_t> selectedFrame)
    {
        auto computeStats = [](const TimingSeries& series)
        {
            SeriesStats stats;
            if (series.count == 0)
                return stats;

            std::vector<float> sorted(series.values.begin(), series.values.begin() + static_cast<std::ptrdiff_t>(series.count));
            std::sort(sorted.begin(), sorted.end());
            float sum = 0.0f;
            for (float value : sorted)
                sum += value;

            stats.last = series.values[(series.head + kHistoryLength - 1) % kHistoryLength];
            stats.average = sum / static_cast<float>(sorted.size());
            stats.minimum = sorted.front();
            stats.maximum = sorted.back();
            stats.p99 = sorted[static_cast<size_t>(0.99 * static_cast<double>(sorted.size() - 1))];
            return stats;
        };

        const TimingSeries* const allSeries[4] = { &intervalMs, &logicMs, &renderMs, &gpuMs };
        for (int i = 0; i < 4; ++i)
        {
            derived.hasSeries[i] = allSeries[i]->count > 0;
            derived.series[i] = computeStats(*allSeries[i]);
        }

        derived.utilization.clear();

        auto findLogic = [this](uint32_t index)
        {
            return std::lower_bound(logicFrames.begin(), logicFrames.end(), index, [](const LogicThreadFrameTiming& frame, uint32_t value) { return frame.tickIndex < value; });
        };
        auto findRender = [this](uint32_t index)
        {
            return std::lower_bound(renderThreadFrames.begin(), renderThreadFrames.end(), index, [](const RenderThreadFrameTiming& frame, uint32_t value) { return frame.frameIndex < value; });
        };
        auto findGpu = [this](uint32_t index)
        {
            return std::lower_bound(gpuFrames.begin(), gpuFrames.end(), index, [](const GpuBlock& frame, uint32_t value) { return frame.frameIndex < value; });
        };

        std::optional<uint32_t> frame = selectedFrame;
        if (frame)
        {
            const auto logic = findLogic(*frame);
            const auto render = findRender(*frame);
            const auto gpu = findGpu(*frame);
            const bool found = (logic != logicFrames.end() && logic->tickIndex == *frame)
                || (render != renderThreadFrames.end() && render->frameIndex == *frame)
                || (gpu != gpuFrames.end() && gpu->frameIndex == *frame);
            if (!found)
                frame.reset();
        }
        derived.utilizationFrame = frame;

        {
            auto first = logicFrames.end();
            auto last = logicFrames.end();
            if (frame)
            {
                const auto it = findLogic(*frame);
                if (it != logicFrames.end() && it->tickIndex == *frame)
                {
                    first = it;
                    last = it + 1;
                }
            }
            else if (!logicFrames.empty())
            {
                const double cutoff = logicFrames.back().beginSeconds - kUtilizationWindowSeconds;
                first = std::partition_point(logicFrames.begin(), logicFrames.end(), [cutoff](const LogicThreadFrameTiming& value) { return value.beginSeconds < cutoff; });
            }

            if (first != last)
            {
                double inputMs = 0.0;
                double preTickMs = 0.0;
                double sceneMs = 0.0;
                double preRenderMs = 0.0;
                double renderSubmitMs = 0.0;
                double blockedMs = 0.0;
                size_t frameCount = 0;
                for (auto it = first; it != last; ++it)
                {
                    inputMs += it->inputMs;
                    preTickMs += it->preTickMs;
                    sceneMs += it->sceneMs;
                    preRenderMs += it->preRenderMs;
                    renderSubmitMs += it->renderSubmitMs;
                    blockedMs += it->blockedMs;
                    ++frameCount;
                }
                derived.utilization.push_back(UtilizationRow{
                    "Logic thread",
                    {
                        { "Input", inputMs, kLogicPhaseColors[0] },
                        { "Pre-tick callback", preTickMs, kLogicPhaseColors[1] },
                        { "Scene tick", sceneMs, kLogicPhaseColors[2] },
                        { "Pre-render callback", preRenderMs, kLogicPhaseColors[3] },
                        { "Render submit", renderSubmitMs, kLogicPhaseColors[4] },
                        { "Blocked on render thread", blockedMs, kIdleColor },
                    },
                    frameCount });
            }
            else if (frame)
            {
                derived.utilization.push_back(UtilizationRow{ "Logic thread", {}, 0, "Not available for this frame" });
            }
        }

        {
            auto first = renderThreadFrames.end();
            auto last = renderThreadFrames.end();
            if (frame)
            {
                const auto it = findRender(*frame);
                if (it != renderThreadFrames.end() && it->frameIndex == *frame)
                {
                    first = it;
                    last = it + 1;
                }
            }
            else if (!renderThreadFrames.empty())
            {
                const double cutoff = renderThreadFrames.back().beginSeconds - kUtilizationWindowSeconds;
                first = std::partition_point(renderThreadFrames.begin(), renderThreadFrames.end(), [cutoff](const RenderThreadFrameTiming& value) { return value.beginSeconds < cutoff; });
            }

            if (first != last)
            {
                double frameMs = 0.0;
                double cullMs = 0.0;
                double recordMs = 0.0;
                double graphBuildMs = 0.0;
                double graphCompileMs = 0.0;
                double submitMs = 0.0;
                double fenceMs = 0.0;
                double swapchainMs = 0.0;
                double commandsMs = 0.0;
                size_t frameCount = 0;
                for (auto it = first; it != last; ++it)
                {
                    frameMs += it->frameMs;
                    cullMs += it->cullMs;
                    recordMs += it->recordMs;
                    graphBuildMs += it->graphBuildMs;
                    graphCompileMs += it->graphCompileMs;
                    submitMs += it->submitMs;
                    fenceMs += it->waitFenceMs;
                    swapchainMs += it->waitAcquireMs + it->waitPresentMs;
                    commandsMs += it->waitCommandsMs;
                    ++frameCount;
                }
                const double commandMs = std::max(frameMs - cullMs - graphBuildMs - graphCompileMs - recordMs - submitMs - fenceMs - swapchainMs - commandsMs, 0.0);
                derived.utilization.push_back(UtilizationRow{
                    "Render thread",
                    {
                        { "Render commands", commandMs, kWorkColor },
                        { "Cull", cullMs, kLogicPhaseColors[2] },
                        { "Render Graph build", graphBuildMs, kLogicPhaseColors[0] },
                        { "Render Graph compile", graphCompileMs, kLogicPhaseColors[3] },
                        { "Record", recordMs, kRecordColor },
                        { "Submit", submitMs, kLogicPhaseColors[4] },
                        { "Idle", fenceMs + swapchainMs + commandsMs, kIdleColor, false, false },
                        { "Wait for GPU", fenceMs, kIdleGpuColor, true },
                        { "Wait for swapchain", swapchainMs, kIdleSwapchainColor, true },
                        { "Wait for commands", commandsMs, kIdleCommandsColor, true },
                    },
                    frameCount });
            }
            else if (frame)
            {
                derived.utilization.push_back(UtilizationRow{ "Render thread", {}, 0, "Not available for this frame" });
            }
        }

        if (!gpuSupported)
        {
            derived.utilization.push_back(UtilizationRow{ "GPU", {}, 0, "Timestamp queries are not supported on this device" });
        }
        else if (frame)
        {
            const auto it = findGpu(*frame);
            if (it != gpuFrames.end() && it->frameIndex == *frame)
            {
                double idleMs = 0.0;
                if (it != gpuFrames.begin())
                {
                    const auto previous = it - 1;
                    idleMs = std::max(it->beginSeconds - (previous->beginSeconds + previous->totalMs * 1e-3), 0.0) * 1e3;
                }
                derived.utilization.push_back(UtilizationRow{ "GPU", { { "Busy", it->totalMs, kGpuColor }, { "Idle before this frame", idleMs, kIdleColor } }, 1, nullptr, false });
            }
            else
            {
                derived.utilization.push_back(UtilizationRow{ "GPU", {}, 0, "Not available for this frame" });
            }
        }
        else
        {
            size_t frameCount = 0;
            double busyMs = 0.0;
            double wallMs = 0.0;
            if (!gpuFrames.empty())
            {
                const GpuBlock& last = gpuFrames.back();
                const double cutoff = last.beginSeconds - kUtilizationWindowSeconds;
                double firstBegin = last.beginSeconds;
                for (auto it = gpuFrames.rbegin(); it != gpuFrames.rend() && it->beginSeconds >= cutoff; ++it)
                {
                    busyMs += it->totalMs;
                    firstBegin = it->beginSeconds;
                    ++frameCount;
                }
                wallMs = (last.beginSeconds + last.totalMs * 1e-3 - firstBegin) * 1000.0;
            }

            if (frameCount >= 2)
                derived.utilization.push_back(UtilizationRow{ "GPU", { { "Busy", busyMs, kGpuColor }, { "Idle", std::max(wallMs - busyMs, 0.0), kIdleColor } }, frameCount, nullptr, false });
            else
                derived.utilization.push_back(UtilizationRow{ "GPU", {}, 0, "Waiting for GPU timings..." });
        }

        derived.passRows.clear();
        derived.passRows.reserve(passes.size());
        std::unordered_map<std::string, size_t> rowIndex;
        rowIndex.reserve(passes.size());
        for (const PassStat& stat : passes)
        {
            rowIndex.emplace(stat.name, derived.passRows.size());
            derived.passRows.push_back(PassRow{ stat });
        }

        const RenderThreadFrameTiming* cpuFrame = nullptr;
        const GpuBlock* gpuFrame = nullptr;
        if (selectedFrame)
        {
            const auto cpu = findRender(*selectedFrame);
            const auto gpu = findGpu(*selectedFrame);
            if (cpu != renderThreadFrames.end() && cpu->frameIndex == *selectedFrame) cpuFrame = &*cpu;
            if (gpu != gpuFrames.end() && gpu->frameIndex == *selectedFrame) gpuFrame = &*gpu;
        }
        else
        {
            if (!renderThreadFrames.empty()) cpuFrame = &renderThreadFrames.back();
            if (!gpuFrames.empty()) gpuFrame = &gpuFrames.back();
        }

        auto getRow = [&](HString name) -> PassRow&
        {
            std::string key(name.toStringView());
            auto [it, inserted] = rowIndex.try_emplace(key, derived.passRows.size());
            if (inserted)
            {
                derived.passRows.emplace_back();
                derived.passRows.back().stat.name = std::move(key);
            }
            return derived.passRows[it->second];
        };
        if (cpuFrame)
            for (const CpuPassTiming& pass : cpuFrame->passes)
            {
                auto& value = getRow(pass.name).cpu;
                value = value.value_or(0.0f) + pass.ms;
            }
        if (gpuFrame)
            for (const GpuPassTiming& pass : gpuFrame->passes)
            {
                auto& value = getRow(pass.name).gpu;
                value = value.value_or(0.0f) + pass.ms;
            }
        for (PassRow& row : derived.passRows)
        {
            if (row.cpu && cpuFrame->recordMs > 0.0f) row.cpuShare = *row.cpu / cpuFrame->recordMs * 100.0f;
            if (row.gpu && gpuFrame->totalMs > 0.0f) row.gpuShare = *row.gpu / gpuFrame->totalMs * 100.0f;
        }
        derived.passSortDirty = true;
        derived.valid = true;
    }

    void Profiler::TimingState::refreshFps()
    {
        fps = FpsStats{};
        fps.valid = true;

        std::vector<float> intervals;
        intervals.reserve(logicFrames.size());
        double totalSeconds = 0.0;
        for (size_t i = 1; i < logicFrames.size(); ++i)
        {
            if (logicFrames[i].tickIndex != logicFrames[i - 1].tickIndex + 1)
                continue;

            const double seconds = logicFrames[i].beginSeconds - logicFrames[i - 1].beginSeconds;
            intervals.push_back(static_cast<float>(seconds * 1e3));
            totalSeconds += seconds;
        }
        if (intervals.empty() || totalSeconds <= 0.0)
            return;

        fps.hasAverage = true;
        fps.average = static_cast<float>(static_cast<double>(intervals.size()) / totalSeconds);
        fps.windowSeconds = static_cast<float>(totalSeconds);

        std::sort(intervals.begin(), intervals.end(), std::greater<float>());
        auto lowFps = [&](double fraction)
        {
            const size_t count = std::max<size_t>(1, static_cast<size_t>(std::ceil(static_cast<double>(intervals.size()) * fraction)));
            double sum = 0.0;
            for (size_t i = 0; i < count; ++i)
                sum += intervals[i];
            return static_cast<float>(1000.0 / (sum / static_cast<double>(count)));
        };

        if (intervals.size() >= kMinFramesForLow1)
        {
            fps.hasLow1 = true;
            fps.low1 = lowFps(0.01);
        }
        if (intervals.size() >= kMinFramesForLow01)
        {
            fps.hasLow01 = true;
            fps.low01 = lowFps(0.001);
        }
    }

    void Profiler::TimingState::clear()
    {
        const bool supported = gpuSupported;
        *this = TimingState{};
        gpuSupported = supported;
    }

    Profiler::Profiler(Engine& engine) :
        EditorWindow("Profiler", "Profiler"),
        mEngine(engine),
        mState(std::make_shared<State>())
    {
        setIcon(ICON_MS_SPEED);
        setOpen(false);
    }

    void Profiler::onDraw()
    {
        const double now = ImGui::GetTime();
        if (!mState->requestInFlight && now - mLastRequestTime >= kSampleIntervalSeconds)
        {
            requestSample();
            mLastRequestTime = now;
        }

        if (ImGui::BeginTabBar("ProfileTabs"))
        {
            if (ImGui::BeginTabItem("Memory"))
            {
                drawMemoryTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Timing"))
            {
                const int frame = ImGui::GetFrameCount();
                if (mTimingLastFrame + 1 != frame)
                {
                    mState->timing.clear();
                    mPaused = false;
                    mSelectedFrame.reset();
                }
                mTimingLastFrame = frame;

                Timer drawTimer;
                drawTimer.start();
                drawTimingTab();
                drawTimer.stop();
                mUiCostMs += (static_cast<float>(drawTimer.totalSeconds() * 1e3) - mUiCostMs) * 0.05f;
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }

    void Profiler::requestSample()
    {
        RenderSystem& renderSystem = mEngine.get<RenderSystem>();
        RenderBackend* backend = &renderSystem.getBackend();
        RenderFrontend& frontend = renderSystem.getFrontend();

        auto promise = std::make_shared<std::promise<RenderProfileSnapshot>>();
        std::future<RenderProfileSnapshot> future = promise->get_future();
        frontend.enqueueLambda(
            [backend, promise](FrameContext&)
            {
                promise->set_value(backend->collectProfileSnapshot());
            }
        );
        frontend.onFutureReady(
            std::move(future),
            [weakState = std::weak_ptr<State>(mState)](RenderProfileSnapshot snapshot)
            {
                if (std::shared_ptr<State> state = weakState.lock())
                    state->record(std::move(snapshot), Platform::getProcessMemoryInfo());
            }
        );
        mState->requestInFlight = true;
    }

    void Profiler::requestTimingSample()
    {
        RenderSystem& renderSystem = mEngine.get<RenderSystem>();
        RenderBackend* backend = &renderSystem.getBackend();
        RenderFrontend& frontend = renderSystem.getFrontend();

        auto promise = std::make_shared<std::promise<RenderTimingSnapshot>>();
        std::future<RenderTimingSnapshot> future = promise->get_future();
        frontend.enqueueLambda(
            [backend, promise](FrameContext&)
            {
                promise->set_value(backend->collectTimingSnapshot());
            }
        );
        frontend.onFutureReady(
            std::move(future),
            [weakState = std::weak_ptr<State>(mState)](RenderTimingSnapshot snapshot)
            {
                if (std::shared_ptr<State> state = weakState.lock())
                {
                    state->timingRequestInFlight = false;
                    state->timing.consume(snapshot);
                }
            }
        );
        mState->timingRequestInFlight = true;
    }

    void Profiler::drawMemoryTab()
    {
        if (!mState->hasSample)
        {
            ImGui::TextDisabled("Waiting for the first sample...");
            return;
        }

        if (ImGui::Button("Clear History"))
            mState->clearHistory();

        if (ImGui::CollapsingHeader("Process", ImGuiTreeNodeFlags_DefaultOpen))
            drawProcessSection();
        if (ImGui::CollapsingHeader("Objects & GC", ImGuiTreeNodeFlags_DefaultOpen))
            drawObjectsGCSection();
        if (ImGui::CollapsingHeader("Device Memory", ImGuiTreeNodeFlags_DefaultOpen))
            drawDeviceMemorySection();
        if (ImGui::CollapsingHeader("Staging Allocator", ImGuiTreeNodeFlags_DefaultOpen))
            drawStagingSection();
    }

    void Profiler::drawProcessSection()
    {
        const ProcessMemoryInfo& process = mState->process;
        ImGui::Text("Private:     %.1f MB", toMegabytes(process.privateBytes));
        ImGui::Text("Working set: %.1f MB (peak %.1f MB)", toMegabytes(process.workingSetBytes), toMegabytes(process.peakWorkingSetBytes));
        plotSeries("Private (MB)", mState->privateMB);
    }

    void Profiler::drawObjectsGCSection()
    {
        GarbageCollector& gc = GarbageCollector::get();
        const GCSettings& settings = gc.getSettings();
        const GCPressure& pressure = gc.getPressure();

        if (ImGui::Button("Force GC"))
            gc.collectGarbage(true);
        ImGui::SameLine();
        const bool canTickSweep = gc.getState() == GarbageCollector::State::Sweeping;
        if (!canTickSweep)
            ImGui::BeginDisabled();
        if (ImGui::Button("Tick Sweep"))
            gc.tickSweep();
        if (!canTickSweep)
            ImGui::EndDisabled();

        struct ClassRow
        {
            const Class* clazz = nullptr;
            size_t active = 0;
            size_t capacity = 0;
            size_t chunks = 0;
            size_t poolBytes = 0;
        };

        std::vector<ClassRow> rows;
        size_t totalActive = 0;
        size_t totalCapacity = 0;
        size_t totalPoolBytes = 0;
        size_t totalChunks = 0;

        for (Class* clazz : Reflection::getClasses())
        {
            const size_t active = clazz->getActiveObjectCount();
            const size_t capacity = clazz->getPoolCapacity();
            const size_t chunks = clazz->getPoolChunkCount();
            const size_t poolBytes = clazz->getPoolMemoryBytes();
            totalActive += active;
            totalCapacity += capacity;
            totalPoolBytes += poolBytes;
            totalChunks += chunks;
            if (capacity > 0 || active > 0)
            {
                rows.push_back(ClassRow{
                    .clazz = clazz,
                    .active = active,
                    .capacity = capacity,
                    .chunks = chunks,
                    .poolBytes = poolBytes
                });
            }
        }

        std::sort(rows.begin(), rows.end(), [](const ClassRow& a, const ClassRow& b)
        {
            if (a.poolBytes != b.poolBytes)
                return a.poolBytes > b.poolBytes;
            if (a.active != b.active)
                return a.active > b.active;
            return a.clazz->getName().toStringView() < b.clazz->getName().toStringView();
        });

        const GCMarkStats& markStats = gc.getLastMarkStats();
        ImGui::Text("State: %s | Roots: %zu | Pending Sweep: %zu | Last GC: %zu objs (%.3f ms | Mark %.3f ms | Sweep %.3f ms)",
            gc.getState() == GarbageCollector::State::Sweeping ? "Sweeping" : "Idle",
            gc.getRootCount(),
            gc.getPendingSweepCount(),
            gc.getLastCollectedCount(),
            gc.getLastCollectDurationMs(), gc.getLastMarkDurationMs(), gc.getLastSweepDurationMs());
        ImGui::Text("Mark Breakdown (%zu pass): Total %.1f us (%.3f ms) | Prepare %.1f us | Trace %.1f us | Collect %.1f us",
            markStats.markPassCount,
            markStats.totalMs * 1000.0, markStats.totalMs,
            markStats.prepareMs * 1000.0,
            markStats.traceMs * 1000.0,
            markStats.collectUnreachableMs * 1000.0);
        const char* poolScanLabel = !markStats.poolScanChecked
            ? "Not Run"
            : (markStats.skippedPoolScan ? "Skipped" : "Scanned");
        ImGui::Text("Mark Objects: Active %zu | Marked %zu (Ordinary %zu + CDO %zu) | PoolScan: %s (pool capacity %zu slots)",
            markStats.activeOrdinaryObjects,
            markStats.markedOrdinaryObjects + markStats.markedDefaultObjects,
            markStats.markedOrdinaryObjects,
            markStats.markedDefaultObjects,
            poolScanLabel,
            markStats.scannedPoolCapacity);
        ImGui::Text("Active Objects: %zu / %zu slots (%zu chunks, %.2f MB pools)",
            totalActive,
            totalCapacity,
            totalChunks,
            toMegabytes(totalPoolBytes));
        ImGui::Text("Pressure: Alloc %zu/%zu | Chunks %zu/%zu | Retired %zu/%zu | Timer %.1f/%.1fs",
            pressure.allocations, settings.allocationThreshold,
            pressure.chunks, settings.chunkThreshold,
            pressure.retired, settings.retiredCountThreshold,
            gc.getElapsedSeconds(), settings.triggerIntervalSeconds);

        if (ImGui::BeginTable("ObjectPools", 6, kTableFlags))
        {
            ImGui::TableSetupColumn("Class");
            ImGui::TableSetupColumn("Active");
            ImGui::TableSetupColumn("Capacity");
            ImGui::TableSetupColumn("Free");
            ImGui::TableSetupColumn("Obj Size");
            ImGui::TableSetupColumn("Pool Memory");
            ImGui::TableHeadersRow();

            for (const ClassRow& row : rows)
            {
                const size_t freeSlots = row.capacity >= row.active ? row.capacity - row.active : 0;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const std::string_view className = row.clazz->getName().toStringView();
                ImGui::TextUnformatted(className.data(), className.data() + className.size());
                ImGui::TableNextColumn();
                ImGui::Text("%zu", row.active);
                ImGui::TableNextColumn();
                ImGui::Text("%zu (%zu)", row.capacity, row.chunks);
                ImGui::TableNextColumn();
                ImGui::Text("%zu", freeSlots);
                ImGui::TableNextColumn();
                ImGui::Text("%zu B", row.clazz->getSize());
                ImGui::TableNextColumn();
                if (row.poolBytes >= 1024 * 1024)
                    ImGui::Text("%.2f MB", toMegabytes(row.poolBytes));
                else
                    ImGui::Text("%.1f KB", static_cast<double>(row.poolBytes) / 1024.0);
            }
            ImGui::EndTable();
        }
    }

    void Profiler::drawDeviceMemorySection()
    {
        const rhi::DeviceMemoryStats& memory = mState->snapshot.deviceMemory;
        if (!memory.supported)
        {
            ImGui::TextDisabled("Not available on this backend");
            return;
        }

        const HostVisibleTotals hostVisible = getHostVisibleTotals(memory);
        ImGui::Text("Host-visible: %.1f MB reserved, %.1f MB allocated", toMegabytes(hostVisible.blockBytes), toMegabytes(hostVisible.allocationBytes));
        plotSeries("Host-visible reserved (MB)", mState->hostVisibleMB);

        if (ImGui::BeginTable("Heaps", 4, kTableFlags))
        {
            ImGui::TableSetupColumn("Heap");
            ImGui::TableSetupColumn("Kind");
            ImGui::TableSetupColumn("Usage (MB)");
            ImGui::TableSetupColumn("Budget (MB)");
            ImGui::TableHeadersRow();
            for (size_t heapIndex = 0; heapIndex < memory.heaps.size(); ++heapIndex)
            {
                const rhi::MemoryHeapStats& heap = memory.heaps[heapIndex];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%zu", heapIndex);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(heap.deviceLocal ? "Device" : "Host");
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", toMegabytes(heap.usageBytes));
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", toMegabytes(heap.budgetBytes));
            }
            ImGui::EndTable();
        }

        if (ImGui::BeginTable("MemoryTypes", 7, kTableFlags))
        {
            ImGui::TableSetupColumn("Type");
            ImGui::TableSetupColumn("Heap");
            ImGui::TableSetupColumn("Flags");
            ImGui::TableSetupColumn("Blocks");
            ImGui::TableSetupColumn("Allocations");
            ImGui::TableSetupColumn("Reserved (MB)");
            ImGui::TableSetupColumn("Allocated (MB)");
            ImGui::TableHeadersRow();
            for (size_t typeIndex = 0; typeIndex < memory.types.size(); ++typeIndex)
            {
                const rhi::MemoryTypeStats& type = memory.types[typeIndex];
                if (type.blockCount == 0)
                    continue;

                std::string flags;
                if (type.deviceLocal)
                    flags += "DeviceLocal ";
                if (type.hostVisible)
                    flags += "HostVisible";

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%zu", typeIndex);
                ImGui::TableNextColumn();
                ImGui::Text("%u", type.heapIndex);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(flags.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%u", type.blockCount);
                ImGui::TableNextColumn();
                ImGui::Text("%u", type.allocationCount);
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", toMegabytes(type.blockBytes));
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", toMegabytes(type.allocationBytes));
            }
            ImGui::EndTable();
        }
    }

    void Profiler::drawStagingSection()
    {
        const StagingAllocatorStats& staging = mState->snapshot.staging;
        ImGui::Text("Pages: %u / %u (%.1f MB each)", staging.pageCount, staging.maxPageCount, toMegabytes(staging.pageSize));
        ImGui::Text("Pending: %u, submitted: %u", staging.pendingPageCount, staging.submittedPageCount);
        ImGui::Text("Transient buffers: %u (%.1f MB)", staging.transientCount, toMegabytes(staging.transientBytes));
        plotSeries("Page pool (MB)", mState->stagingMB);
    }

    void Profiler::plotSeries(const char* label, const HistorySeries& series) const
    {
        const State& state = *mState;
        if (state.count == 0)
            return;

        const size_t latestIndex = (state.head + kHistoryLength - 1) % kHistoryLength;
        char overlay[64];
        std::snprintf(overlay, sizeof(overlay), "%s: %.1f", label, series[latestIndex]);

        const int offset = state.count < kHistoryLength ? 0 : static_cast<int>(state.head);
        ImGui::PlotLines(std::string("##").append(label).c_str(), series.data(), static_cast<int>(state.count), offset, overlay, FLT_MAX, FLT_MAX, ImVec2(0, 48));
    }

    void Profiler::drawTimingTab()
    {
        if (ImGui::Button("Clear History"))
        {
            mState->timing.clear();
            mPaused = false;
            mSelectedFrame.reset();
        }
        ImGui::SameLine();
        ImGui::Checkbox("Pause", &mPaused);
        if (mWasPaused && !mPaused)
            mSelectedFrame.reset();
        ImGui::SameLine();
        ImGui::TextDisabled("Profiler UI: %.2f ms", mUiCostMs);
        mState->timing.frozen = mPaused;

        const double now = ImGui::GetTime();
        if (!mPaused)
        {
            mEngine.requestTimingCapture();
            for (const LogicThreadFrameTiming& logicTiming : mEngine.takeLogicTimings())
                mState->timing.pushLogic(logicTiming);

            if (!mState->timingRequestInFlight && now - mLastTimingRequestTime >= kTimingSampleIntervalSeconds)
            {
                requestTimingSample();
                mLastTimingRequestTime = now;
            }
        }

        TimingState& timing = mState->timing;
        if (!timing.hasLogic && !timing.hasRenderThread)
        {
            mWasPaused = mPaused;
            ImGui::TextDisabled("Collecting frame timings...");
            return;
        }

        const bool pauseStarted = mPaused && !mWasPaused;
        mWasPaused = mPaused;
        if (!timing.derived.valid || pauseStarted || mSelectedFrame != mDerivedSelection || (!mPaused && now - mLastDerivedTime >= kDerivedIntervalSeconds))
        {
            timing.refreshDerived(mSelectedFrame);
            mDerivedSelection = mSelectedFrame;
            mLastDerivedTime = now;
        }
        if (!timing.fps.valid || pauseStarted || (!mPaused && now - mLastFpsTime >= kFpsIntervalSeconds))
        {
            timing.refreshFps();
            mLastFpsTime = now;
        }

        if (timing.fps.hasAverage)
        {
            ImGui::Text("FPS %.0f", timing.fps.average);
            ImGui::SameLine(0.0f, 24.0f);
            if (timing.fps.hasLow1)
                ImGui::Text("1%% low %.0f", timing.fps.low1);
            else
                ImGui::TextDisabled("1%% low -");
            ImGui::SameLine(0.0f, 24.0f);
            if (timing.fps.hasLow01)
                ImGui::Text("0.1%% low %.0f", timing.fps.low01);
            else
                ImGui::TextDisabled("0.1%% low -");
            ImGui::SameLine(0.0f, 24.0f);
            ImGui::TextDisabled("(last %.0f s)", timing.fps.windowSeconds);
        }
        else
        {
            ImGui::TextDisabled("FPS -");
        }

        if (ImGui::CollapsingHeader("Timeline", ImGuiTreeNodeFlags_DefaultOpen))
            drawTimeline();
        if (ImGui::CollapsingHeader("Summary", ImGuiTreeNodeFlags_DefaultOpen))
            drawTimingSummary();
        if (ImGui::CollapsingHeader("Utilization", ImGuiTreeNodeFlags_DefaultOpen))
            drawUtilization();
        if (ImGui::CollapsingHeader("Passes", ImGuiTreeNodeFlags_DefaultOpen))
            drawPassTable();
    }

    void Profiler::drawTimingSummary()
    {
        const DerivedStats& derived = mState->timing.derived;

        struct Row
        {
            const char* label;
            int index;
        };
        const Row rows[] = {
            { "Frame interval", 0 },
            { "Logic thread", 1 },
            { "Render thread", 2 },
            { "GPU", 3 },
        };

        if (ImGui::BeginTable("TimingSummary", 6, kTableFlags))
        {
            ImGui::TableSetupColumn("Thread");
            ImGui::TableSetupColumn("Last (ms)");
            ImGui::TableSetupColumn("Avg");
            ImGui::TableSetupColumn("Min");
            ImGui::TableSetupColumn("Max");
            ImGui::TableSetupColumn("P99");
            ImGui::TableHeadersRow();
            for (const Row& row : rows)
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(row.label);
                if (!derived.hasSeries[row.index])
                {
                    for (int column = 1; column < 6; ++column)
                    {
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("-");
                    }
                    continue;
                }

                const SeriesStats& stats = derived.series[row.index];
                for (float value : { stats.last, stats.average, stats.minimum, stats.maximum, stats.p99 })
                {
                    ImGui::TableNextColumn();
                    ImGui::Text("%.2f", value);
                }
            }
            ImGui::EndTable();
        }
    }

    void Profiler::drawTimeline()
    {
        const TimingState& timing = mState->timing;

        ImGui::SetNextItemWidth(160.0f);
        ImGui::SliderFloat("Window", &mTimelineWindowMs, 0.5f, 1000.0f, "%.1f ms", ImGuiSliderFlags_Logarithmic);

        double latestEnd = DBL_MAX;
        double dataBegin = DBL_MAX;
        bool hasData = false;
        if (!timing.logicFrames.empty())
        {
            const LogicThreadFrameTiming& frame = timing.logicFrames.back();
            latestEnd = std::min(latestEnd, frame.beginSeconds + frame.tickMs * 1e-3);
            dataBegin = std::min(dataBegin, timing.logicFrames.front().beginSeconds);
            hasData = true;
        }
        if (!timing.renderThreadFrames.empty())
        {
            const RenderThreadFrameTiming& frame = timing.renderThreadFrames.back();
            latestEnd = std::min(latestEnd, frame.beginSeconds + frame.frameMs * 1e-3);
            dataBegin = std::min(dataBegin, timing.renderThreadFrames.front().beginSeconds);
            hasData = true;
        }
        if (timing.gpuSupported && !timing.gpuFrames.empty())
        {
            const GpuBlock& frame = timing.gpuFrames.back();
            latestEnd = std::min(latestEnd, frame.beginSeconds + frame.totalMs * 1e-3);
            dataBegin = std::min(dataBegin, timing.gpuFrames.front().beginSeconds);
            hasData = true;
        }
        if (!hasData)
        {
            ImGui::TextDisabled("Waiting for frames...");
            return;
        }
        if (!mPaused)
            mTimelineEndSeconds = latestEnd;

        const double windowSeconds = mTimelineWindowMs * 1e-3;
        const double endSeconds = mTimelineEndSeconds;
        const double startSeconds = endSeconds - windowSeconds;

        const float labelWidth = ImGui::CalcTextSize("Render thread").x + 8.0f;
        const float textHeight = ImGui::GetTextLineHeight();
        const float rulerHeight = textHeight + 4.0f;
        const float rowHeight = ImGui::GetFrameHeight();
        const float rowGap = 4.0f;
        const float plotWidth = std::max(ImGui::GetContentRegionAvail().x - labelWidth, 1.0f);
        const float totalHeight = rulerHeight + 3.0f * rowHeight + 2.0f * rowGap;

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 plotMin(origin.x + labelWidth, origin.y);
        const ImVec2 plotMax(plotMin.x + plotWidth, origin.y + totalHeight);
        ImGui::InvisibleButton("##Timeline", ImVec2(labelWidth + plotWidth, totalHeight));
        const bool hovered = ImGui::IsItemHovered();
        const bool plotActive = ImGui::IsItemActive();
        const bool plotReleased = ImGui::IsItemDeactivated();
        const bool plotRightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
        const ImVec2 mouse = ImGui::GetMousePos();
        ImDrawList* drawList = ImGui::GetWindowDrawList();

        const float rowTop[3] = {
            origin.y + rulerHeight,
            origin.y + rulerHeight + (rowHeight + rowGap),
            origin.y + rulerHeight + 2.0f * (rowHeight + rowGap),
        };
        const char* const rowLabels[3] = { "Logic thread", "Render thread", "GPU" };

        auto toX = [&](double seconds)
        {
            return plotMin.x + static_cast<float>((seconds - startSeconds) / windowSeconds) * plotWidth;
        };
        struct PendingRect
        {
            bool valid = false;
            float x0 = 0.0f;
            float x1 = 0.0f;
            ImU32 color = 0;
        };
        struct FrameLabel
        {
            ImVec2 position;
            char text[16];
        };
        PendingRect pending[3];
        FrameLabel labels[256];
        size_t labelCount = 0;

        auto flushRow = [&](int row)
        {
            PendingRect& rect = pending[row];
            if (!rect.valid)
                return;

            const ImVec2 spanMin(rect.x0, rowTop[row]);
            const ImVec2 spanMax(std::max(rect.x1, rect.x0 + 1.0f), rowTop[row] + rowHeight);
            drawList->AddRectFilled(spanMin, spanMax, rect.color);
            drawList->AddRect(spanMin, spanMax, kTimelineBackground);
            rect.valid = false;
        };
        auto fillSpan = [&](int row, double beginSeconds, double durationMs, ImU32 color)
        {
            const float x0 = toX(beginSeconds);
            const float x1 = toX(beginSeconds + durationMs * 1e-3);
            if (x1 < plotMin.x || x0 > plotMax.x)
                return;

            PendingRect& rect = pending[row];
            if (rect.valid && x0 - rect.x1 < 1.0f && (x1 - x0 < 2.0f || rect.x1 - rect.x0 < 2.0f))
            {
                rect.x1 = std::max(rect.x1, x1);
                return;
            }
            flushRow(row);
            rect = PendingRect{ true, x0, x1, color };
        };
        auto labelFrame = [&](int row, double beginSeconds, double durationMs, uint32_t frameIndex)
        {
            const float visibleX0 = std::max(toX(beginSeconds), plotMin.x);
            const float visibleX1 = std::min(toX(beginSeconds + durationMs * 1e-3), plotMax.x);
            if (visibleX1 - visibleX0 < kMinLabelPixels || labelCount >= std::size(labels))
                return;

            FrameLabel& label = labels[labelCount];
            std::snprintf(label.text, sizeof(label.text), "#%u", frameIndex);
            if (visibleX1 - visibleX0 < ImGui::CalcTextSize(label.text).x + 6.0f)
                return;
            label.position = ImVec2(visibleX0 + 3.0f, rowTop[row] + (rowHeight - textHeight) * 0.5f);
            ++labelCount;
        };
        auto firstEndingAfter = [](const auto& frames, auto endOf, double seconds)
        {
            return std::partition_point(frames.begin(), frames.end(), [&](const auto& frame) { return endOf(frame) < seconds; });
        };

        const double mouseSeconds = startSeconds + static_cast<double>(mouse.x - plotMin.x) / plotWidth * windowSeconds;
        auto frameIndexAt = [&](int row, double seconds) -> std::optional<uint32_t>
        {
            if (row == 0)
            {
                const auto it = firstEndingAfter(timing.logicFrames, [](const LogicThreadFrameTiming& frame) { return frame.beginSeconds + frame.tickMs * 1e-3; }, seconds);
                if (it != timing.logicFrames.end() && seconds >= it->beginSeconds)
                    return it->tickIndex;
            }
            else if (row == 1)
            {
                const auto it = firstEndingAfter(timing.renderThreadFrames, [](const RenderThreadFrameTiming& frame) { return frame.beginSeconds + frame.frameMs * 1e-3; }, seconds);
                if (it != timing.renderThreadFrames.end() && seconds >= it->beginSeconds)
                    return it->frameIndex;
            }
            else if (timing.gpuSupported)
            {
                const auto it = firstEndingAfter(timing.gpuFrames, [](const auto& frame) { return frame.beginSeconds + frame.totalMs * 1e-3; }, seconds);
                if (it != timing.gpuFrames.end() && seconds >= it->beginSeconds)
                    return it->frameIndex;
            }
            return std::nullopt;
        };

        auto hitFrameAtMouse = [&]() -> std::optional<uint32_t>
        {
            for (int row = 0; row < 3; ++row)
            {
                if (mouse.x >= plotMin.x && mouse.x <= plotMax.x && mouse.y >= rowTop[row] && mouse.y <= rowTop[row] + rowHeight)
                    return frameIndexAt(row, mouseSeconds);
            }
            return std::nullopt;
        };

        if (plotActive && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f))
        {
            const double deltaSeconds = static_cast<double>(ImGui::GetIO().MouseDelta.x) / plotWidth * windowSeconds;
            mTimelineEndSeconds = std::clamp(endSeconds - deltaSeconds, std::min(dataBegin + windowSeconds, latestEnd), latestEnd);
            mPaused = true;
        }

        if (hovered && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f)
        {
            const float newWindowMs = std::clamp(mTimelineWindowMs * std::pow(0.8f, ImGui::GetIO().MouseWheel), 0.5f, 1000.0f);
            const double ratio = static_cast<double>(newWindowMs) / mTimelineWindowMs;
            mTimelineWindowMs = newWindowMs;
            mTimelineEndSeconds = std::min(mouseSeconds + (endSeconds - mouseSeconds) * ratio, latestEnd);
            mPaused = true;
        }

        auto frameExtent = [&](uint32_t selected, double& begin, double& end)
        {
            begin = DBL_MAX;
            end = -DBL_MAX;
            auto include = [&](double frameBegin, double frameEnd)
            {
                begin = std::min(begin, frameBegin);
                end = std::max(end, frameEnd);
            };

            const auto logic = std::lower_bound(timing.logicFrames.begin(), timing.logicFrames.end(), selected, [](const LogicThreadFrameTiming& frame, uint32_t index) { return frame.tickIndex < index; });
            if (logic != timing.logicFrames.end() && logic->tickIndex == selected)
                include(logic->beginSeconds, logic->beginSeconds + logic->tickMs * 1e-3);

            const auto render = std::lower_bound(timing.renderThreadFrames.begin(), timing.renderThreadFrames.end(), selected, [](const RenderThreadFrameTiming& frame, uint32_t index) { return frame.frameIndex < index; });
            if (render != timing.renderThreadFrames.end() && render->frameIndex == selected)
                include(render->beginSeconds, render->beginSeconds + render->frameMs * 1e-3);

            if (timing.gpuSupported)
            {
                const auto gpu = std::lower_bound(timing.gpuFrames.begin(), timing.gpuFrames.end(), selected, [](const auto& frame, uint32_t index) { return frame.frameIndex < index; });
                if (gpu != timing.gpuFrames.end() && gpu->frameIndex == selected)
                    include(gpu->beginSeconds, gpu->beginSeconds + gpu->totalMs * 1e-3);
            }
            return begin <= end;
        };

        bool navigated = false;
        if (mSelectedFrame && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput)
        {
            int direction = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
                direction = -1;
            else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
                direction = 1;

            if (direction != 0)
            {
                const auto it = std::lower_bound(timing.logicFrames.begin(), timing.logicFrames.end(), *mSelectedFrame, [](const LogicThreadFrameTiming& frame, uint32_t index) { return frame.tickIndex < index; });
                std::optional<uint32_t> neighbor;
                if (direction < 0)
                {
                    if (it != timing.logicFrames.begin())
                        neighbor = (it - 1)->tickIndex;
                }
                else
                {
                    const auto next = (it != timing.logicFrames.end() && it->tickIndex == *mSelectedFrame) ? it + 1 : it;
                    if (next != timing.logicFrames.end())
                        neighbor = next->tickIndex;
                }

                if (neighbor)
                {
                    mSelectedFrame = neighbor;
                    mPaused = true;
                    navigated = true;
                }
            }
        }

        double selectionBegin = 0.0;
        double selectionEnd = 0.0;
        const bool hasSelection = mSelectedFrame && frameExtent(*mSelectedFrame, selectionBegin, selectionEnd);
        if (navigated && hasSelection && (selectionBegin < startSeconds || selectionEnd > endSeconds))
            mTimelineEndSeconds = (selectionBegin + selectionEnd) * 0.5 + windowSeconds * 0.5;

        drawList->AddRectFilled(plotMin, plotMax, kTimelineBackground);
        for (int row = 0; row < 3; ++row)
            drawList->AddRectFilled(ImVec2(plotMin.x, rowTop[row]), ImVec2(plotMax.x, rowTop[row] + rowHeight), kTimelineLane);

        const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        drawList->AddText(origin, textColor, "ms");
        for (int row = 0; row < 3; ++row)
            drawList->AddText(ImVec2(origin.x, rowTop[row] + (rowHeight - textHeight) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), rowLabels[row]);

        drawList->PushClipRect(plotMin, plotMax, true);

        constexpr float kStepCandidatesMs[] = { 0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f, 200.0f, 500.0f };
        float stepMs = kStepCandidatesMs[std::size(kStepCandidatesMs) - 1];
        for (float candidate : kStepCandidatesMs)
        {
            if (candidate / mTimelineWindowMs * plotWidth >= 60.0f)
            {
                stepMs = candidate;
                break;
            }
        }
        for (int step = 0;; ++step)
        {
            const double seconds = endSeconds - step * stepMs * 1e-3;
            if (seconds < startSeconds)
                break;

            const float x = toX(seconds);
            drawList->AddLine(ImVec2(x, plotMin.y), ImVec2(x, plotMax.y), IM_COL32(255, 255, 255, 40));
            char text[16];
            std::snprintf(text, sizeof(text), stepMs < 0.1f ? "%.2f" : (stepMs < 1.0f ? "%.1f" : "%.0f"), -step * stepMs);
            drawList->AddText(ImVec2(x + 3.0f, origin.y), textColor, text);
        }

        auto drawWorkFrame = [&](int row, double begin, double end, const std::vector<TimeSpan>& blockedSpans, ImU32 color, uint32_t frameIndex)
        {
            double cursor = begin;
            double longestBegin = begin;
            double longestSeconds = 0.0;
            auto drawWork = [&](double from, double to)
            {
                if (to <= from)
                    return;
                fillSpan(row, from, (to - from) * 1e3, color);
                if (to - from > longestSeconds)
                {
                    longestBegin = from;
                    longestSeconds = to - from;
                }
            };
            for (const TimeSpan& span : blockedSpans)
            {
                drawWork(cursor, span.beginSeconds);
                cursor = std::max(cursor, span.beginSeconds + span.durationMs * 1e-3);
            }
            drawWork(cursor, end);
            labelFrame(row, longestBegin, longestSeconds * 1e3, frameIndex);
        };

        for (auto it = firstEndingAfter(timing.logicFrames, [](const LogicThreadFrameTiming& frame) { return frame.beginSeconds + frame.tickMs * 1e-3; }, startSeconds);
            it != timing.logicFrames.end() && it->beginSeconds <= endSeconds; ++it)
        {
            drawWorkFrame(0, it->beginSeconds, it->beginSeconds + it->tickMs * 1e-3, it->blockedSpans, frameColor(it->tickIndex), it->tickIndex);
        }
        flushRow(0);

        for (auto it = firstEndingAfter(timing.renderThreadFrames, [](const RenderThreadFrameTiming& frame) { return frame.beginSeconds + frame.frameMs * 1e-3; }, startSeconds);
            it != timing.renderThreadFrames.end() && it->beginSeconds <= endSeconds; ++it)
        {
            drawWorkFrame(1, it->beginSeconds, it->beginSeconds + it->frameMs * 1e-3, it->blockedSpans, frameColor(it->frameIndex), it->frameIndex);
        }
        flushRow(1);

        if (timing.gpuSupported)
        {
            for (auto it = firstEndingAfter(timing.gpuFrames, [](const auto& frame) { return frame.beginSeconds + frame.totalMs * 1e-3; }, startSeconds);
                it != timing.gpuFrames.end() && it->beginSeconds <= endSeconds; ++it)
            {
                fillSpan(2, it->beginSeconds, it->totalMs, frameColor(it->frameIndex));
                labelFrame(2, it->beginSeconds, it->totalMs, it->frameIndex);
            }
            flushRow(2);
        }

        for (size_t i = 0; i < labelCount; ++i)
            drawList->AddText(labels[i].position, IM_COL32(255, 255, 255, 230), labels[i].text);

        if (hasSelection)
        {
            const float left = toX(selectionBegin);
            const float right = toX(selectionEnd);
            const ImU32 dimColor = IM_COL32(0, 0, 0, 150);
            if (left > plotMin.x)
                drawList->AddRectFilled(plotMin, ImVec2(std::min(left, plotMax.x), plotMax.y), dimColor);
            if (right < plotMax.x)
                drawList->AddRectFilled(ImVec2(std::max(right, plotMin.x), plotMin.y), plotMax, dimColor);
            drawList->AddLine(ImVec2(left, plotMin.y), ImVec2(left, plotMax.y), IM_COL32(255, 255, 255, 220), 1.5f);
            drawList->AddLine(ImVec2(right, plotMin.y), ImVec2(right, plotMax.y), IM_COL32(255, 255, 255, 220), 1.5f);
        }

        drawList->PopClipRect();

        constexpr float kScrollHeight = 10.0f;
        ImGui::SetCursorScreenPos(ImVec2(plotMin.x, plotMax.y + 3.0f));
        ImGui::InvisibleButton("##TimelineScroll", ImVec2(plotWidth, kScrollHeight));
        {
            const double span = latestEnd - dataBegin;
            const double scrollable = span - windowSeconds;
            const float thumbWidth = span > 0.0 ? std::min(plotWidth, std::max(24.0f, plotWidth * static_cast<float>(windowSeconds / span))) : plotWidth;
            const float travel = plotWidth - thumbWidth;
            double position = scrollable > 0.0 ? std::clamp((endSeconds - windowSeconds - dataBegin) / scrollable, 0.0, 1.0) : 0.0;
            if (ImGui::IsItemActive() && scrollable > 0.0 && travel > 0.0)
            {
                position = std::clamp(static_cast<double>(mouse.x - plotMin.x - thumbWidth * 0.5f) / travel, 0.0, 1.0);
                mTimelineEndSeconds = dataBegin + position * scrollable + windowSeconds;
                mPaused = true;
            }

            const ImVec2 trackMin(plotMin.x, plotMax.y + 3.0f);
            const float thumbX = trackMin.x + static_cast<float>(position) * travel;
            drawList->AddRectFilled(trackMin, ImVec2(trackMin.x + plotWidth, trackMin.y + kScrollHeight), kTimelineLane);
            drawList->AddRectFilled(ImVec2(thumbX, trackMin.y), ImVec2(thumbX + thumbWidth, trackMin.y + kScrollHeight), IM_COL32(150, 150, 160, ImGui::IsItemActive() ? 230 : 170));
        }

        const ImVec2 dragDelta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 4.0f);
        if (plotReleased && hovered && dragDelta.x == 0.0f && dragDelta.y == 0.0f)
        {
            if (const std::optional<uint32_t> hit = hitFrameAtMouse())
            {
                mSelectedFrame = hit;
                mPaused = true;
            }
            else
            {
                mSelectedFrame.reset();
            }
        }

        if (plotRightClicked)
            ImGui::OpenPopup("##TimelineMenu");
        if (ImGui::BeginPopup("##TimelineMenu"))
        {
            if (ImGui::MenuItem("Fit frame to window", nullptr, false, hasSelection))
            {
                const double length = selectionEnd - selectionBegin;
                const double margin = length * 0.02;
                mTimelineWindowMs = std::clamp(static_cast<float>((length + 2.0 * margin) * 1e3), 0.5f, 1000.0f);
                mTimelineEndSeconds = selectionEnd + margin;
                mPaused = true;
            }
            if (ImGui::MenuItem("Clear selection", nullptr, false, mSelectedFrame.has_value()))
                mSelectedFrame.reset();
            ImGui::EndPopup();
        }

        if (!hovered || mouse.x < plotMin.x || mouse.x > plotMax.x)
            return;

        for (int row = 0; row < 3; ++row)
        {
            if (mouse.y < rowTop[row] || mouse.y > rowTop[row] + rowHeight)
                continue;

            if (row == 0)
            {
                const auto it = firstEndingAfter(timing.logicFrames, [](const LogicThreadFrameTiming& frame) { return frame.beginSeconds + frame.tickMs * 1e-3; }, mouseSeconds);
                if (it != timing.logicFrames.end() && mouseSeconds >= it->beginSeconds)
                {
                    const LogicThreadFrameTiming& frame = *it;
                    ImGui::BeginTooltip();
                    ImGui::Text("Logic thread frame #%u  %.2f ms", frame.tickIndex, frame.tickMs);
                    ImGui::EndTooltip();
                }
            }
            else if (row == 1)
            {
                const auto it = firstEndingAfter(timing.renderThreadFrames, [](const RenderThreadFrameTiming& frame) { return frame.beginSeconds + frame.frameMs * 1e-3; }, mouseSeconds);
                if (it != timing.renderThreadFrames.end() && mouseSeconds >= it->beginSeconds)
                {
                    const RenderThreadFrameTiming& frame = *it;
                    ImGui::BeginTooltip();
                    ImGui::Text("Render thread frame #%u  %.2f ms", frame.frameIndex, frame.frameMs);
                    ImGui::EndTooltip();
                }
            }
            else if (timing.gpuSupported)
            {
                const auto it = firstEndingAfter(timing.gpuFrames, [](const auto& frame) { return frame.beginSeconds + frame.totalMs * 1e-3; }, mouseSeconds);
                if (it != timing.gpuFrames.end() && mouseSeconds >= it->beginSeconds)
                {
                    const GpuBlock& frame = *it;
                    ImGui::BeginTooltip();
                    ImGui::Text("GPU frame #%u  %.2f ms", frame.frameIndex, frame.totalMs);
                    ImGui::EndTooltip();
                }
            }
            break;
        }
    }

    void Profiler::drawUtilization()
    {
        const DerivedStats& derived = mState->timing.derived;
        if (!ImGui::BeginTable("Utilization", 3, kTableFlags))
            return;

        ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        char title[40];
        if (derived.utilizationFrame)
            std::snprintf(title, sizeof(title), "Time split (frame #%u)", *derived.utilizationFrame);
        else
            std::snprintf(title, sizeof(title), "Time split (last 1 s)");
        ImGui::TableSetupColumn(title, ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("##Bar", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableHeadersRow();

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float swatchSize = ImGui::GetTextLineHeight();
        for (const UtilizationRow& row : derived.utilization)
        {
            double totalMs = 0.0;
            for (const UtilizationSegment& segment : row.segments)
            {
                if (segment.inBar)
                    totalMs += segment.ms;
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.name);
            if (row.showTotal && !row.note && totalMs > 0.0 && row.frameCount > 0)
                ImGui::TextDisabled("%.2f ms/frame", totalMs / static_cast<double>(row.frameCount));

            ImGui::TableNextColumn();
            if (row.note || totalMs <= 0.0)
            {
                ImGui::TextDisabled("%s", row.note ? row.note : "-");
                continue;
            }

            for (const UtilizationSegment& segment : row.segments)
            {
                if (segment.indented)
                    ImGui::Indent(swatchSize * 1.5f);
                const ImVec2 swatchOrigin = ImGui::GetCursorScreenPos();
                drawList->AddRectFilled(swatchOrigin, ImVec2(swatchOrigin.x + swatchSize, swatchOrigin.y + swatchSize), segment.color);
                ImGui::Dummy(ImVec2(swatchSize, swatchSize));
                ImGui::SameLine();
                ImGui::Text("%s  %.0f%%  (%.2f ms/frame)", segment.label, segment.ms / totalMs * 100.0, segment.ms / static_cast<double>(row.frameCount));
                if (segment.indented)
                    ImGui::Unindent(swatchSize * 1.5f);
            }

            ImGui::TableNextColumn();
            const float width = ImGui::GetContentRegionAvail().x;
            const float height = ImGui::GetFrameHeight();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            float x = origin.x;
            for (const UtilizationSegment& segment : row.segments)
            {
                if (!segment.inBar)
                    continue;

                const float segmentWidth = width * static_cast<float>(segment.ms / totalMs);
                if (segmentWidth >= 0.5f)
                    drawList->AddRectFilled(ImVec2(x, origin.y), ImVec2(x + segmentWidth, origin.y + height), segment.color);
                x += segmentWidth;
            }
            drawList->AddRect(origin, ImVec2(origin.x + width, origin.y + height), ImGui::GetColorU32(ImGuiCol_Border));
            ImGui::Dummy(ImVec2(width, height));
        }
        ImGui::EndTable();
    }

    void Profiler::drawPassTable()
    {
        TimingState& timing = mState->timing;
        if (!timing.hasRenderThread && !timing.hasGpu)
        {
            ImGui::TextDisabled("Waiting for pass timings...");
            return;
        }
        if (!timing.gpuSupported)
            ImGui::TextDisabled("GPU timestamp queries are not supported");
        if (ImGui::BeginTable("GpuPasses", 7, kTableFlags | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Sortable, ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 16.0f)))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Pass");
            ImGui::TableSetupColumn("CPU (ms)");
            ImGui::TableSetupColumn("CPU Avg (ms)");
            ImGui::TableSetupColumn("CPU Share (%)");
            ImGui::TableSetupColumn("GPU (ms)");
            ImGui::TableSetupColumn("GPU Avg (ms)", ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending);
            ImGui::TableSetupColumn("GPU Share (%)");
            ImGui::TableHeadersRow();
            if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsCount && (specs->SpecsDirty || timing.derived.passSortDirty))
            {
                const auto spec = specs->Specs[0];
                auto value = [&](const PassRow& row) -> std::optional<float> {
                    switch (spec.ColumnIndex) {
                    case 1: return row.cpu;
                    case 2: return row.stat.hasCpuAverage ? std::optional<float>(row.stat.cpuAverageMs) : std::nullopt;
                    case 3: return row.cpuShare;
                    case 4: return row.gpu;
                    case 5: return row.stat.hasGpuAverage ? std::optional<float>(row.stat.averageMs) : std::nullopt;
                    case 6: return row.gpuShare;
                    default: return std::nullopt;
                    }
                };
                auto& rows = timing.derived.passRows;
                std::sort(rows.begin(), rows.end(), [&](const PassRow& a, const PassRow& b) {
                    if (spec.ColumnIndex == 0)
                        return spec.SortDirection == ImGuiSortDirection_Ascending ? a.stat.name < b.stat.name : a.stat.name > b.stat.name;
                    const auto av = value(a), bv = value(b);
                    if (av.has_value() != bv.has_value()) return av.has_value();
                    if (!av || *av == *bv) return a.stat.name < b.stat.name;
                    return spec.SortDirection == ImGuiSortDirection_Ascending ? *av < *bv : *av > *bv;
                });
                specs->SpecsDirty = false;
                timing.derived.passSortDirty = false;
            }
            auto drawValue = [](std::optional<float> value, const char* format) {
                if (value) ImGui::Text(format, *value); else ImGui::TextDisabled("-");
            };
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(timing.derived.passRows.size()));
            while (clipper.Step())
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                {
                    const PassRow& row = timing.derived.passRows[static_cast<size_t>(i)];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(row.stat.name.c_str());
                    ImGui::TableNextColumn(); drawValue(row.cpu, "%.3f");
                    ImGui::TableNextColumn(); drawValue(row.stat.hasCpuAverage ? std::optional<float>(row.stat.cpuAverageMs) : std::nullopt, "%.3f");
                    ImGui::TableNextColumn(); drawValue(row.cpuShare, "%.1f");
                    ImGui::TableNextColumn(); drawValue(row.gpu, "%.3f");
                    ImGui::TableNextColumn(); drawValue(row.stat.hasGpuAverage ? std::optional<float>(row.stat.averageMs) : std::nullopt, "%.3f");
                    ImGui::TableNextColumn(); drawValue(row.gpuShare, "%.1f");
                }
            ImGui::EndTable();
        }
    }
}
