// GSplat2 的 splat 渲染 vertex/fragment shader。与生产版本(Shader/GSplat/GSplat.slang)
// 同一套 EWA splatting 数学与函数签名风格(struct 返回 + SV_Target 标在返回值上, 而不是用
// out 参数 —— WGSL target 不支持 out 参数上的系统值语义), 区别是没有 instance 变换(单个
// 静态世界空间场景, splat 位置已经是世界坐标), 直接用 ViewDataBuffer.worldToView。

struct ViewData
{
    float4x4 worldToView;
    float4x4 viewToClip;
    float4 resolution;
};
[[vk::binding(0, 0)]]
ConstantBuffer<ViewData> ViewDataBuffer;

struct GPUSplatData
{
    float3 position;
    float padding;
    uint3 sigma;
    uint color;
};
[[vk::binding(1, 0)]]
StructuredBuffer<GPUSplatData> GPUSplatDataBuffer;

[[vk::binding(2, 0)]]
StructuredBuffer<uint> VisibleSplatIndexBuffer;

// Triangle_Strip 的 "Z" 字形顶点顺序(左下, 右下, 左上, 右上), 不能用 fan 那种绕一圈的顺序,
// 否则每个 splat 只会画出四边形里的一半(4 个顶点按 strip 拼成 2 个三角形依赖这个顺序)
static constexpr float3 kQuadPositions[4] = {
    float3(-1, -1, 0),
    float3(-1,  1, 0),
    float3( 1, -1, 0),
    float3( 1,  1, 0)
};

struct V2F
{
    float4 svPosition : SV_Position;
    float2 quadPosition : TEXCOORD0;
    float4 color : TEXCOORD1;
};

[shader("vertex")]
V2F VertexMain(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
    const uint splatIndex = VisibleSplatIndexBuffer[instanceID];
    const GPUSplatData splatData = GPUSplatDataBuffer[splatIndex];

    V2F v2f;
    v2f.quadPosition = kQuadPositions[vertexID].xy;
    v2f.color = unpackUnorm4x8ToFloat(splatData.color);

    const float4 viewSpace = mul(float4(splatData.position, 1), ViewDataBuffer.worldToView);
    float4 clipSpace = mul(viewSpace, ViewDataBuffer.viewToClip);
    clipSpace *= 1.0 / clipSpace.w;
    if (any(abs(clipSpace.xyz) > float3(1.0)))
    {
        v2f.svPosition = float4(0, 0, 2.0, 1.0);
        return v2f;
    }

    const float2 focal = float2(
        0.5 * ViewDataBuffer.resolution.x * ViewDataBuffer.viewToClip[0][0],
        0.5 * ViewDataBuffer.resolution.y * ViewDataBuffer.viewToClip[1][1]
    );
    const float3x3 J = float3x3(
        focal.x / viewSpace.z, 0.0, -(focal.x * viewSpace.x) / (viewSpace.z * viewSpace.z),
        0.0, focal.y / viewSpace.z, -(focal.y * viewSpace.y) / (viewSpace.z * viewSpace.z),
        0.0, 0.0, 0.0
    );

    const float3x3 W = transpose(float3x3(ViewDataBuffer.worldToView));

    const float3x3 T = mul(J, W);
    const float2 u1 = unpackHalf2x16ToFloat(splatData.sigma[0]);
    const float2 u2 = unpackHalf2x16ToFloat(splatData.sigma[1]);
    const float2 u3 = unpackHalf2x16ToFloat(splatData.sigma[2]);
    const float3x3 Vrk = float3x3(
        u1.x, u1.y, u2.x,
        u1.y, u2.y, u3.x,
        u2.x, u3.x, u3.y
    ) * 4;
    const float3x3 cov2d = mul(mul(T, Vrk), transpose(T));

    const float diagonal1 = cov2d[0][0] + 0.3;
    const float offDiagonal = cov2d[0][1];
    const float diagonal2 = cov2d[1][1] + 0.3;

    const float mid = (diagonal1 + diagonal2) * 0.5;
    const float radius = length(float2((diagonal1 - diagonal2) * 0.5, offDiagonal));
    const float lambda1 = mid + radius;
    const float lambda2 = max(mid - radius, 0.1);
    const float vmin = min(1024.0, min(ViewDataBuffer.resolution.x, ViewDataBuffer.resolution.y));
    const float l1 = 2.0 * min(sqrt(2.0 * lambda1), vmin);
    const float l2 = 2.0 * min(sqrt(2.0 * lambda2), vmin);

    const float2 diagonalVector = normalize(float2(offDiagonal, lambda1 - diagonal1));
    const float2 majorAxis = l1 * diagonalVector;
    const float2 minorAxis = l2 * float2(diagonalVector.y, -diagonalVector.x);

    const float2 vCenter = clipSpace.xy;
    v2f.svPosition = float4(
        vCenter
        + kQuadPositions[vertexID].x * majorAxis * ViewDataBuffer.resolution.zw
        + kQuadPositions[vertexID].y * minorAxis * ViewDataBuffer.resolution.zw,
        clipSpace.z, 1.0
    );
    return v2f;
}

[shader("fragment")]
float4 FragmentMain(in V2F v2f) : SV_Target
{
    const float A = dot(v2f.quadPosition, v2f.quadPosition);
    if (A > 1.0)
        discard;
    const float B = exp(-A * 4.0) * v2f.color.a;
    return float4(v2f.color.rgb, B);
}
