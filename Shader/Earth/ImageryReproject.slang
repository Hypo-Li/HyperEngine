struct ReprojectJob
{
    uint targetLayer;
    uint rowCount;
    float uOrigin;
    float uScale;
    float rowAnchor;
    float sinLatAnchor;
    float cosLatAnchor;
    float latSpan;
    float rowsPerMercatorUnit;
    float padding0;
    float padding1;
    float padding2;
    uint4 sourceLayers0;
    uint4 sourceLayers1;
};

[[vk::binding(0, 0)]]
Texture2DArray<float4> SourceTiles;

[[vk::binding(1, 0)]]
SamplerState SourceSampler;

[[vk::binding(2, 0)]]
[format("rgba8")]
WTexture2DArray<float4> TargetTiles;

[[vk::binding(3, 0)]]
StructuredBuffer<ReprojectJob> Jobs;

struct PushConstants
{
    uint jobCount;
};
[[vk::push_constant]]
PushConstants kPushConstants;

static const float kTileSize = 256.0;
static const float kMaxAtanhArgument = 0.999999;

float sinSmall(float x)
{
    const float x2 = x * x;
    return x * (1.0 + x2 * (-1.0 / 6.0 + x2 * (1.0 / 120.0 + x2 * (-1.0 / 5040.0 + x2 * (1.0 / 362880.0 + x2 * (-1.0 / 39916800.0))))));
}

float cosSmall(float x)
{
    const float x2 = x * x;
    return 1.0 + x2 * (-0.5 + x2 * (1.0 / 24.0 + x2 * (-1.0 / 720.0 + x2 * (1.0 / 40320.0 + x2 * (-1.0 / 3628800.0 + x2 * (1.0 / 479001600.0))))));
}

float atanhStable(float x)
{
    const float x2 = x * x;
    if (abs(x) < 0.1)
        return x * (1.0 + x2 * (1.0 / 3.0 + x2 * (1.0 / 5.0 + x2 * (1.0 / 7.0 + x2 * (1.0 / 9.0)))));
    return 0.5 * log((1.0 + x) / (1.0 - x));
}

uint getSourceLayer(ReprojectJob job, uint row)
{
    return row < 4u ? job.sourceLayers0[row] : job.sourceLayers1[row - 4u];
}

float4 sampleSourceRow(ReprojectJob job, uint row, float2 uv, float2 gradX, float2 gradY)
{
    return SourceTiles.SampleGrad(SourceSampler, float3(uv, float(getSourceLayer(job, row))), gradX, gradY);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    if (dispatchThreadID.z >= kPushConstants.jobCount)
        return;

    const ReprojectJob job = Jobs[dispatchThreadID.z];
    const float u = (float(dispatchThreadID.x) + 0.5) / kTileSize;
    const float t = (float(dispatchThreadID.y) + 0.5) / kTileSize;

    const float dLat = (0.5 - t) * job.latSpan;
    const float sinHalf = sinSmall(0.5 * dLat);
    const float cosHalf = cosSmall(0.5 * dLat);
    const float sinDLat = 2.0 * sinHalf * cosHalf;
    const float cosDLat = cosHalf * cosHalf - sinHalf * sinHalf;

    const float sinDiff = 2.0 * (job.cosLatAnchor * cosHalf - job.sinLatAnchor * sinHalf) * sinHalf;
    const float denominator = job.cosLatAnchor * job.cosLatAnchor - job.sinLatAnchor * sinDiff;
    const float atanhArgument = clamp(sinDiff / denominator, -kMaxAtanhArgument, kMaxAtanhArgument);
    const float rowCoord = clamp(job.rowAnchor - job.rowsPerMercatorUnit * atanhStable(atanhArgument), 0.0, float(job.rowCount));

    const float cosLat = max(job.cosLatAnchor * cosDLat - job.sinLatAnchor * sinDLat, 1.0e-4);
    const float2 gradX = float2(job.uScale / kTileSize, 0.0);
    const float2 gradY = float2(0.0, job.rowsPerMercatorUnit * job.latSpan / (kTileSize * cosLat));

    const uint row = min(uint(rowCoord), job.rowCount - 1u);
    const float rowFrac = rowCoord - float(row);
    const float2 uv = float2(job.uOrigin + job.uScale * u, rowFrac);

    const float blendHalfWidth = max(0.5 * gradY.y, 0.5 / kTileSize);
    const float nextWeight = (row + 1u < job.rowCount) ? clamp((rowFrac - (1.0 - blendHalfWidth)) / (2.0 * blendHalfWidth), 0.0, 0.5) : 0.0;
    const float previousWeight = (row > 0u) ? clamp((blendHalfWidth - rowFrac) / (2.0 * blendHalfWidth), 0.0, 0.5) : 0.0;

    float4 color = sampleSourceRow(job, row, uv, gradX, gradY) * (1.0 - nextWeight - previousWeight);
    if (nextWeight > 0.0)
        color += sampleSourceRow(job, row + 1u, float2(uv.x, rowFrac - 1.0), gradX, gradY) * nextWeight;
    if (previousWeight > 0.0)
        color += sampleSourceRow(job, row - 1u, float2(uv.x, rowFrac + 1.0), gradX, gradY) * previousWeight;

    TargetTiles.Store(uint3(dispatchThreadID.xy, job.targetLayer), color);
}
