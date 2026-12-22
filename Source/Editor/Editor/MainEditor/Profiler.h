#pragma once
#include "../EditorWindow.h"

#include <Platform/Platform.h>
#include <RenderBase/Profiling/FrameTiming.h>
#include <RenderBase/RenderBackend.h>

#include <array>
#include <cstddef>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace hyp
{
    class Engine;
}

namespace hyp::ed
{
    class Profiler : public EditorWindow
    {
    public:
        explicit Profiler(Engine& engine);

    protected:
        void onDraw() override;

    private:
        static constexpr size_t kHistoryLength = 240;

        using HistorySeries = std::array<float, kHistoryLength>;

        struct TimingSeries
        {
            HistorySeries values{};
            size_t head = 0;
            size_t count = 0;

            void push(float value) noexcept;
        };

        struct PassStat
        {
            std::string name;
            float averageMs = 0.0f;
            float cpuAverageMs = 0.0f;
            bool hasGpuAverage = false;
            bool hasCpuAverage = false;
            uint32_t lastSeen = 0;
        };

        struct PassRow
        {
            PassStat stat;
            std::optional<float> cpu;
            std::optional<float> gpu;
            std::optional<float> cpuShare;
            std::optional<float> gpuShare;
        };

        struct GpuBlock
        {
            uint32_t frameIndex = 0;
            double beginSeconds = 0.0;
            float totalMs = 0.0f;
            std::vector<GpuPassTiming> passes;
        };

        struct SeriesStats
        {
            float last = 0.0f;
            float average = 0.0f;
            float minimum = 0.0f;
            float maximum = 0.0f;
            float p99 = 0.0f;
        };

        struct UtilizationSegment
        {
            const char* label;
            double ms;
            ImU32 color;
            bool indented = false;
            bool inBar = true;
        };

        struct UtilizationRow
        {
            const char* name;
            std::vector<UtilizationSegment> segments;
            size_t frameCount = 0;
            const char* note = nullptr;
            bool showTotal = true;
        };

        struct FpsStats
        {
            bool valid = false;
            bool hasAverage = false;
            bool hasLow1 = false;
            bool hasLow01 = false;
            float average = 0.0f;
            float low1 = 0.0f;
            float low01 = 0.0f;
            float windowSeconds = 0.0f;
        };

        struct DerivedStats
        {
            bool valid = false;
            SeriesStats series[4];
            bool hasSeries[4] = {};
            std::vector<UtilizationRow> utilization;
            std::optional<uint32_t> utilizationFrame;
            std::vector<PassRow> passRows;
            bool passSortDirty = true;
        };

        struct TimingState
        {
            TimingSeries logicMs;
            TimingSeries renderMs;
            TimingSeries gpuMs;
            TimingSeries intervalMs;

            bool gpuSupported = true;
            bool frozen = false;
            bool hasLogic = false;
            bool hasRenderThread = false;
            bool hasGpu = false;

            std::vector<PassStat> passes;
            std::unordered_map<std::string, size_t> passIndex;
            uint32_t gpuFrameCounter = 0;

            std::deque<LogicThreadFrameTiming> logicFrames;
            std::deque<RenderThreadFrameTiming> renderThreadFrames;
            std::deque<GpuBlock> gpuFrames;

            DerivedStats derived;
            FpsStats fps;

            void pushLogic(const LogicThreadFrameTiming& timing);
            void consume(RenderTimingSnapshot& timing);
            void trim();
            void refreshDerived(std::optional<uint32_t> selectedFrame);
            void refreshFps();
            void clear();
        };

        // 回传回调通过 weak_ptr 访问它, 窗口先销毁时结果被丢弃
        struct State
        {
            bool requestInFlight = false;
            bool timingRequestInFlight = false;
            bool hasSample = false;
            RenderProfileSnapshot snapshot;
            ProcessMemoryInfo process;

            HistorySeries privateMB{};
            HistorySeries hostVisibleMB{};
            HistorySeries stagingMB{};
            size_t head = 0;
            size_t count = 0;

            TimingState timing;

            void record(RenderProfileSnapshot newSnapshot, const ProcessMemoryInfo& newProcess);
            void clearHistory() noexcept;
        };

        void requestSample();
        void requestTimingSample();

        void drawMemoryTab();
        void drawProcessSection();
        void drawObjectsGCSection();
        void drawDeviceMemorySection();
        void drawStagingSection();

        void drawTimingTab();
        void drawTimingSummary();
        void drawTimeline();
        void drawUtilization();
        void drawPassTable();

        void plotSeries(const char* label, const HistorySeries& series) const;

    private:
        Engine& mEngine;
        std::shared_ptr<State> mState;
        double mLastRequestTime = -1.0e9;
        double mLastTimingRequestTime = -1.0e9;
        double mLastDerivedTime = -1.0e9;
        double mLastFpsTime = -1.0e9;
        int mTimingLastFrame = -2;
        float mTimelineWindowMs = 250.0f;
        float mUiCostMs = 0.0f;
        bool mPaused = false;
        bool mWasPaused = false;
        std::optional<uint32_t> mSelectedFrame;
        std::optional<uint32_t> mDerivedSelection;
        double mTimelineEndSeconds = 0.0;
    };
}
