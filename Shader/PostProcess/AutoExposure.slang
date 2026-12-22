#include "../Common/Binding.slang"

[[vk::binding(0, 2)]]
StructuredBuffer<float> Histogram;

// x: adapted exposure scale, y: target exposure scale,
// z: measured average scene luminance, w: PreExposure used for this frame.
[[vk::binding(1, 2)]]
RWStructuredBuffer<float4> AutoExposureData;

static const uint kExposureCompensationCurveSampleCount = 128u;

struct ExposureCompensationCurveData
{
    float4 samples[32];
};

[[vk::binding(2, 2)]]
ConstantBuffer<ExposureCompensationCurveData> ExposureCompensationCurve;

struct AutoExposureConstants
{
    float histogramScale;
    float histogramBias;
    float exposureLowPercent;
    float exposureHighPercent;

    float minAverageLuminance;
    float maxAverageLuminance;
    float exposureSpeedUp;
    float exposureSpeedDown;

    float exponentialUpM;
    float exponentialDownM;
    float startDistance;
    float preExposure;

    float exposureCompensationScale;
    float manualExposureScale;
    uint exposureMode;
    uint forceTarget;
};
[[vk::push_constant]]
AutoExposureConstants PC;

static constexpr uint kHistogramBucketCount = 64;
static constexpr float kMiddleGrey = 0.18;

float histogramBucketToLogLuminance(uint bucket)
{
    float position = float(bucket) / float(kHistogramBucketCount - 1u);
    return (position - PC.histogramBias) / PC.histogramScale;
}

float computeAverageSceneLuminance()
{
    float histogramSum = 0.0;
    for (uint i = 0u; i < kHistogramBucketCount; ++i)
        histogramSum += Histogram[i];

    float lowRemaining = histogramSum * PC.exposureLowPercent;
    float highRemaining = histogramSum * PC.exposureHighPercent;
    float weightedLogLuminance = 0.0;
    float retainedWeight = 0.0;

    for (uint i = 0u; i < kHistogramBucketCount; ++i)
    {
        float weight = Histogram[i];

        float lowRemoval = min(weight, lowRemaining);
        weight -= lowRemoval;
        lowRemaining -= lowRemoval;
        highRemaining -= lowRemoval;

        weight = min(weight, max(highRemaining, 0.0));
        highRemaining -= weight;

        weightedLogLuminance += histogramBucketToLogLuminance(i) * weight;
        retainedWeight += weight;
    }

    if (retainedWeight <= 0.000001)
        return PC.minAverageLuminance;
    return exp2(weightedLogLuminance / retainedWeight);
}

float adaptExposureScale(float current, float target)
{
    float logCurrent = log2(max(current, 0.0001));
    float logTarget = log2(max(target, 0.0001));
    float difference = logTarget - logCurrent;

    // A smaller scale darkens the image, which happens when the measured scene becomes
    // brighter. Keep the existing SpeedUp/SpeedDown meaning while adapting scale directly.
    float speed = difference < 0.0 ? PC.exposureSpeedUp : PC.exposureSpeedDown;
    float exponentialM = difference < 0.0 ? PC.exponentialUpM : PC.exponentialDownM;

    float deltaTime = clamp(uFrameData.deltaTime, 0.0, 0.1);
    float exponentialFactor = (1.0 - exp2(-deltaTime * speed)) * exponentialM;
    float exponentialResult = lerp(logCurrent, logTarget, exponentialFactor);

    float linearStep = deltaTime * speed;
    float linearResult = logCurrent + clamp(difference, -linearStep, linearStep);
    float adapted = abs(difference) > PC.startDistance ? linearResult : exponentialResult;
    return exp2(adapted);
}

float sampleExposureCompensationCurve(float sceneLogLuminance)
{
    // The CPU samples the curve uniformly over histogramMinEV100..histogramMaxEV100.
    // The luminanceMax offset cancels out when normalized through the same histogram mapping.
    float samplePosition = saturate(sceneLogLuminance * PC.histogramScale + PC.histogramBias) *
        float(kExposureCompensationCurveSampleCount - 1u);
    uint index0 = uint(floor(samplePosition));
    uint index1 = min(index0 + 1u, kExposureCompensationCurveSampleCount - 1u);
    const float4 sample0 = ExposureCompensationCurve.samples[index0 / 4u];
    const float4 sample1 = ExposureCompensationCurve.samples[index1 / 4u];
    const float value0 = sample0[index0 % 4u];
    const float value1 = sample1[index1 % 4u];
    return lerp(value0, value1, frac(samplePosition));
}

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain()
{
    float preExposure = max(PC.preExposure, 0.0001);

    // ExposureMode::Manual == 0, ExposureMode::Automatic == 1.
    if (PC.exposureMode == 0u)
    {
        AutoExposureData[0] = float4(
            PC.manualExposureScale,
            PC.manualExposureScale,
            0.0,
            preExposure);
        return;
    }

    float averageSceneLuminance = computeAverageSceneLuminance();
    float targetAverageLuminance = clamp(
        averageSceneLuminance,
        PC.minAverageLuminance,
        PC.maxAverageLuminance);
    float targetExposureDenominator = targetAverageLuminance / kMiddleGrey;
    float sceneLogLuminance = log2(max(averageSceneLuminance, 0.0001));
    float curveCompensationScale = exp2(sampleExposureCompensationCurve(sceneLogLuminance));
    float totalCompensationScale = PC.exposureCompensationScale * curveCompensationScale;
    float targetExposureScale = totalCompensationScale /
        max(targetExposureDenominator, 0.0001);

    float adaptedExposureScale = targetExposureScale;
    if (PC.forceTarget == 0u)
    {
        // Adapt the scale itself: reconstructing a denominator from the previous scale would
        // incorrectly use this frame's curve compensation for last frame's compensation.
        float oldExposureScale = max(AutoExposureData[0].x, 0.0001);
        adaptedExposureScale = adaptExposureScale(oldExposureScale, targetExposureScale);
    }

    float minExposureScale = totalCompensationScale /
        max(PC.maxAverageLuminance / kMiddleGrey, 0.0001);
    float maxExposureScale = totalCompensationScale /
        max(PC.minAverageLuminance / kMiddleGrey, 0.0001);
    adaptedExposureScale = clamp(adaptedExposureScale, minExposureScale, maxExposureScale);

    AutoExposureData[0] = float4(
        adaptedExposureScale,
        targetExposureScale,
        averageSceneLuminance,
        preExposure);
}
