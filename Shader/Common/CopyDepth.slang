// 把源深度纹理原样写进目标深度附件——纯粹的深度拷贝, 没有颜色输出。给需要"跟场景深度做硬件
// 深度测试, 但又要在同一个 render pass 里采样另一份深度做手动重建"这种场景用: 拷贝出来的这份是
// 完全独立的 VkImage, 跟源纹理不存在任何子视图/别名关系, 可以放心当深度附件测试, 不会和源纹理
// 自己的采样用途在同一个 pass 里产生 layout 冲突。见 DirectLightingPass.cpp 里光源体积球那段的
// 用法和注释。

[[vk::binding(0, 0)]]
DepthTexture2D SourceDepthImage;

#if COMPENSATE_JITTER
// 源深度是带 TAA 抖动的投影写的, 目标要对齐无抖动的像素网格: sampleOffset 是同一表面点在源深度
// 里相对目标像素的偏移(像素)
struct CopyDepthPushConstants
{
    float2 sampleOffset;
};
[[vk::push_constant]]
CopyDepthPushConstants kPushConstants;

static const float kSlopeScale = 0.5;
#endif

static constexpr float2 kPositions[3] = {
    float2(-1, -3),
    float2( 3,  1),
    float2(-1,  1)
};

[shader("vertex")]
float4 VertexMain(in uint vertexID : SV_VertexID) : SV_Position
{
    return float4(kPositions[vertexID], 0, 1);
}

struct FSOutput
{
    float depth : SV_Depth;
};

// 裸标量 "float FragmentMain(...) : SV_Depth" 在 Slang 的 WGSL 后端会被错误降级成
// @location(0) 颜色输出而非 @builtin(frag_depth)(已用 slangc -target wgsl 验证), 必须用结构体包一层。
[shader("fragment")]
FSOutput FragmentMain(in float4 svPosition : SV_Position)
{
    FSOutput output;
#if COMPENSATE_JITTER
    // 平面的设备深度在屏幕空间是线性的, 在连续位置上双线性重建比取最近像素精确; 2x2 邻域的深度
    // 跨度超过 5% 视为轮廓, 退回取最远值, 避免插出不存在的深度
    float2 samplePosition = svPosition.xy + kPushConstants.sampleOffset - 0.5;
    int2 corner = int2(floor(samplePosition));
    float2 weight = samplePosition - float2(corner);
    uint width, height;
    SourceDepthImage.GetDimensions(width, height);
    int2 lo = int2(0, 0);
    int2 hi = int2(width, height) - 1;
    float d00 = SourceDepthImage[uint2(clamp(corner, lo, hi))].r;
    float d10 = SourceDepthImage[uint2(clamp(corner + int2(1, 0), lo, hi))].r;
    float d01 = SourceDepthImage[uint2(clamp(corner + int2(0, 1), lo, hi))].r;
    float d11 = SourceDepthImage[uint2(clamp(corner + int2(1, 1), lo, hi))].r;
    float minDepth = min(min(d00, d10), min(d01, d11));
    float maxDepth = max(max(d00, d10), max(d01, d11));
    float bilinearDepth = lerp(lerp(d00, d10, weight.x), lerp(d01, d11, weight.x), weight.y);
    // 沿屏幕 x/y 的深度变化量之和, 乘 kSlopeScale 往远处(reversed-Z 下更小)推, 余量与坡度成正比
    float slope = abs(d10 + d11 - d00 - d01) * 0.5 + abs(d01 + d11 - d00 - d10) * 0.5;
    output.depth = maxDepth <= minDepth * 1.05 ? max(bilinearDepth - kSlopeScale * slope, 0.0) : minDepth;
#else
    output.depth = SourceDepthImage[uint2(svPosition.xy)].r;
#endif
    return output;
}
