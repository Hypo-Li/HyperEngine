// HZB mip0: 从全分辨率深度缓冲 2x2 归约。算法照抄 Shader/Common/HZBSeed.slang, 两处差异:
//   - 绑定在 set 0(VirtualGeometry 的 pass 全用 set 0), 不是主渲染器的 set 2;
//   - 只留 R = Furthest(reversed-Z 下的 min)。遮挡判据只需要"这个 texel 里最远的已绘制表面",
//     Closest 通道是给屏幕空间追踪用的, 这里不需要, 格式从 RG32F 降成 R32F。
//
// mip0 的尺寸是 bit_ceil(sceneExtent) >> 1, 必然是 2 的幂, 可能比 ceil(sceneExtent/2) 大一截
// (1080 会被 bit_ceil 顶到 2048)。超出深度缓冲范围的 texel 用 clamp-to-edge 复制最近的有效
// 像素, 不写死 0——写 0 会在 reduce 的 min 归约里把覆盖到真实几何的粗 mip texel 也拖成 0。

[[vk::binding(0, 0)]]
DepthTexture2D SceneDepth;

[[vk::binding(1, 0)]]
[format("r32f")]
WTexture2D<float> HZBMip0;

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint dstWidth, dstHeight;
    HZBMip0.GetDimensions(dstWidth, dstHeight);
    if (dispatchThreadID.x >= dstWidth || dispatchThreadID.y >= dstHeight)
        return;

    uint srcWidth, srcHeight;
    SceneDepth.GetDimensions(srcWidth, srcHeight);
    const uint2 maxCoord = uint2(srcWidth - 1u, srcHeight - 1u);
    const uint2 srcBase = min(dispatchThreadID.xy * 2u, maxCoord);

    const float depth00 = SceneDepth[srcBase];
    const float depth10 = SceneDepth[min(srcBase + uint2(1u, 0u), maxCoord)];
    const float depth01 = SceneDepth[min(srcBase + uint2(0u, 1u), maxCoord)];
    const float depth11 = SceneDepth[min(srcBase + uint2(1u, 1u), maxCoord)];

    const float furthest = min(min(depth00, depth10), min(depth01, depth11));

    HZBMip0.Store(dispatchThreadID.xy, furthest);
}
