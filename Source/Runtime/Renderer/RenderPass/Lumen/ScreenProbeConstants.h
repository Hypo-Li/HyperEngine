#pragma once
#include <algorithm>
#include <cstdint>

#include <Core/Math/Math.h>

namespace hyp
{
    enum class ScreenProbeIrradianceFormat : uint32_t
    {
        SH3 = 0,
        Octahedral = 1,
    };

    // Must match SCREEN_PROBE_IRRADIANCE_FORMAT in Shader/ScreenProbe/ScreenProbeIrradianceFormat.slang.
    constexpr ScreenProbeIrradianceFormat kScreenProbeIrradianceFormat = ScreenProbeIrradianceFormat::SH3;

    // Must match the corresponding constants in Shader/ScreenProbe/ScreenProbeCommon.slang.
    constexpr uint32_t kScreenProbeDownsampleFactor = 16u;
    constexpr float kScreenProbeAdaptiveProbeAllocationFraction = 0.5f;
    constexpr uint32_t kScreenProbeIrradianceWithBorderResolution = 8u;
    constexpr uint32_t kScreenProbeRadianceSHDirectionalTexelsPerProbe = 6u;

    constexpr size_t kScreenProbeIrradianceTextureCount =
        kScreenProbeIrradianceFormat == ScreenProbeIrradianceFormat::SH3 ? 2u : 1u;

    inline uint2 getScreenProbeTileGridSize(uint2 viewExtent)
    {
        return uint2(
            std::max((viewExtent.x + kScreenProbeDownsampleFactor - 1u) / kScreenProbeDownsampleFactor, 1u),
            std::max((viewExtent.y + kScreenProbeDownsampleFactor - 1u) / kScreenProbeDownsampleFactor, 1u));
    }

    inline uint32_t getScreenProbeMaxNumAdaptiveProbes(uint2 tileGridSize)
    {
        uint32_t numUniformProbes = tileGridSize.x * tileGridSize.y;
        return static_cast<uint32_t>(float(numUniformProbes) * kScreenProbeAdaptiveProbeAllocationFraction);
    }

    inline uint2 getScreenProbeAtlasViewSize(uint2 tileGridSize)
    {
        uint32_t maxNumAdaptiveProbes = getScreenProbeMaxNumAdaptiveProbes(tileGridSize);
        uint32_t extraRows = (maxNumAdaptiveProbes + std::max(tileGridSize.x, 1u) - 1u) / std::max(tileGridSize.x, 1u);
        return uint2(tileGridSize.x, tileGridSize.y + extraRows);
    }
}
