// 逐像素对比主画面和"强制 level 0"的参考图: 写一张差异热力图, 并统计误差。
// 误差 = RGB 三个通道里差得最多的那个(0..1); 统计先在线程组内用 groupshared 汇总, 每个线程组只做
// 一次全局原子操作。

[[vk::binding(0, 0)]]
Texture2D<float4> MainColor;

[[vk::binding(1, 0)]]
Texture2D<float4> ReferenceColor;

[[vk::binding(2, 0)]]
[format("rgba8")]
WTexture2D<float4> OutDiff;

// [0] = 误差和(每像素 error * kSumScale 取整后累加), [1] = 最大误差(0..255), [2] = 误差超过阈值的像素数。
[[vk::binding(3, 0)]]
RWStructuredBuffer<Atomic<uint>> Stats;

struct PushConstants
{
    float gain; // 热力图里误差的放大倍数
};
[[vk::push_constant]]
PushConstants kPushConstants;

static const float kSumScale = 512.0;         // 与 C++ 侧 ResolvePass.cpp 的 kCompareSumScale 一致
static const float kBadErrorThreshold = 8.0;  // 0..255, 与 C++ 侧 ResolvePass.h 的 kBadErrorThreshold 一致

groupshared Atomic<uint> gStats[3];

float3 heatColor(float t)
{
    const float3 jet = saturate(float3(1.5 - abs(4.0 * t - 3.0), 1.5 - abs(4.0 * t - 2.0), 1.5 - abs(4.0 * t - 1.0)));
    return jet * saturate(t * 4.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    if (groupIndex < 3u)
        gStats[groupIndex].store(0u);
    GroupMemoryBarrierWithGroupSync();

    uint width, height;
    MainColor.GetDimensions(width, height);
    if (dispatchThreadID.x < width && dispatchThreadID.y < height)
    {
        const float3 delta = abs(MainColor[dispatchThreadID.xy].rgb - ReferenceColor[dispatchThreadID.xy].rgb);
        const float error = max(delta.r, max(delta.g, delta.b));
        const float error255 = error * 255.0;

        OutDiff.Store(dispatchThreadID.xy, float4(heatColor(saturate(error * kPushConstants.gain)), 1.0));

        gStats[0].add(uint(error * kSumScale + 0.5));
        gStats[1].max(uint(error255 + 0.5));
        if (error255 > kBadErrorThreshold)
            gStats[2].add(1u);
    }
    GroupMemoryBarrierWithGroupSync();

    if (groupIndex < 3u)
    {
        const uint value = gStats[groupIndex].load();
        if (value != 0u)
        {
            if (groupIndex == 1u)
                Stats[1].max(value);
            else
                Stats[groupIndex].add(value);
        }
    }
}
