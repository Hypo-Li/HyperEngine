// HZB mip N ← mip N-1 的 2x2 min 归约。算法照抄 Shader/Common/HZBReduce.slang, 差异同
// VirtualGeometry/HZBSeed.slang: set 0、只留 Furthest 一个通道。
//
// mip0 尺寸是 2 的幂, 所以每一级都恰好是上一级的一半(直到某个轴到 1), 2x2 footprint 永远完整
// 覆盖——这是 HZB 保守性的前提。非 2 的幂时会出现奇数尺寸, 钳位取样会让粗 mip 覆盖不全它的
// footprint, min 值偏大, 判据 `ndcZ < F` 就会把不该剔的剔掉、画面开洞。

[[vk::binding(0, 0)]]
Texture2D<float> SrcHZBMip;

[[vk::binding(1, 0)]]
[format("r32f")]
WTexture2D<float> DstHZBMip;

[shader("compute")]
[numthreads(8, 8, 1)]
void ComputeMain(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint dstWidth, dstHeight;
    DstHZBMip.GetDimensions(dstWidth, dstHeight);
    if (dispatchThreadID.x >= dstWidth || dispatchThreadID.y >= dstHeight)
        return;

    uint srcWidth, srcHeight;
    SrcHZBMip.GetDimensions(srcWidth, srcHeight);
    const uint2 maxCoord = uint2(srcWidth - 1u, srcHeight - 1u);
    const uint2 srcBase = dispatchThreadID.xy * 2u;

    // 某个轴已经降到 1 时钳位会把同一个 texel 取两次, min 不受影响。
    const float depth00 = SrcHZBMip[min(srcBase, maxCoord)];
    const float depth10 = SrcHZBMip[min(srcBase + uint2(1u, 0u), maxCoord)];
    const float depth01 = SrcHZBMip[min(srcBase + uint2(0u, 1u), maxCoord)];
    const float depth11 = SrcHZBMip[min(srcBase + uint2(1u, 1u), maxCoord)];

    DstHZBMip.Store(dispatchThreadID.xy, min(min(depth00, depth10), min(depth01, depth11)));
}
