#pragma once
#include <Core/Common/HString.h>

#include <cstdint>
#include <vector>

namespace hyp
{
    struct TimeSpan
    {
        double beginSeconds = 0.0;
        float durationMs = 0.0f;
    };

    struct LogicThreadFrameTiming
    {
        uint32_t tickIndex = 0;
        double beginSeconds = 0.0;
        float intervalMs = 0.0f;
        float tickMs = 0.0f;
        float blockedMs = 0.0f;
        float inputMs = 0.0f;
        float preTickMs = 0.0f;
        float sceneMs = 0.0f;
        float preRenderMs = 0.0f;
        float renderSubmitMs = 0.0f;
        std::vector<TimeSpan> blockedSpans;
    };

    struct CpuPassTiming
    {
        HString name;
        float ms = 0.0f;
    };

    struct RenderThreadFrameTiming
    {
        uint32_t frameIndex = 0;
        double beginSeconds = 0.0;
        float frameMs = 0.0f;
        float prepareMs = 0.0f;
        float cullMs = 0.0f;
        float recordMs = 0.0f;
        float graphBuildMs = 0.0f;
        float graphCompileMs = 0.0f;
        float submitMs = 0.0f;
        std::vector<CpuPassTiming> passes;
        float waitFenceMs = 0.0f;
        float waitAcquireMs = 0.0f;
        float waitPresentMs = 0.0f;
        float waitCommandsMs = 0.0f;
        std::vector<TimeSpan> blockedSpans;
    };

    struct GpuPassTiming
    {
        HString name;
        float ms = 0.0f;
    };

    struct GpuFrameTiming
    {
        uint32_t frameIndex = 0;
        double beginSeconds = 0.0;
        float totalMs = 0.0f;
        std::vector<GpuPassTiming> passes;
    };

    struct RenderTimingSnapshot
    {
        bool gpuSupported = false;
        std::vector<RenderThreadFrameTiming> renderThreadFrames;
        std::vector<GpuFrameTiming> gpuFrames;
    };
}
