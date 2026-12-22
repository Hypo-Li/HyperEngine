struct GizmoSolidInstance
{
    float4x4 objectToClip;
    float4x4 objectToView;
    float4 color;
    float4 arcParams;
};
[[vk::binding(0, 2)]]
StructuredBuffer<GizmoSolidInstance> gInstances;

[[vk::binding(1, 2)]]
DepthTexture2D SceneDepthImage;

struct GizmoSolidPushConstants
{
    uint instanceOffset;
    uint shape;
    uint depthReset;
    uint overlay;
};
[[vk::push_constant]]
GizmoSolidPushConstants kPushConstants;

struct GizmoVertex
{
    float3 position;
    float3 normal;
};

GizmoVertex makeVertex(float3 position, float3 normal)
{
    GizmoVertex vertex;
    vertex.position = position;
    vertex.normal = normal;
    return vertex;
}

static const uint kSegments = 16;
static const float kTwoPi = 6.28318530718;

float3 ringPoint(uint segment, float z)
{
    float angle = kTwoPi * float(segment) / float(kSegments);
    return float3(cos(angle), sin(angle), z);
}

// 单位圆柱: 半径 1, 沿 +Z 从 0 到 1
GizmoVertex cylinderVertex(uint vertexId)
{
    if (vertexId < kSegments * 6)
    {
        uint segment = vertexId / 6;
        uint corner = vertexId % 6;
        uint nextSegment = (corner == 1 || corner == 4 || corner == 5) ? 1 : 0;
        float z = (corner == 2 || corner == 3 || corner == 5) ? 1.0 : 0.0;
        float3 position = ringPoint(segment + nextSegment, z);
        return makeVertex(position, float3(position.xy, 0.0));
    }

    uint capVertexId = vertexId - kSegments * 6;
    float z = capVertexId >= kSegments * 3 ? 1.0 : 0.0;
    float3 capNormal = float3(0.0, 0.0, z > 0.5 ? 1.0 : -1.0);
    capVertexId = capVertexId % (kSegments * 3);
    uint segment = capVertexId / 3;
    uint corner = capVertexId % 3;
    if (corner == 0)
        return makeVertex(float3(0.0, 0.0, z), capNormal);
    return makeVertex(ringPoint(segment + corner - 1, z), capNormal);
}

// 单位圆锥: 底面半径 1 在 z=0, 锥尖在 z=1
GizmoVertex coneVertex(uint vertexId)
{
    bool isBase = vertexId >= kSegments * 3;
    uint faceVertexId = isBase ? vertexId - kSegments * 3 : vertexId;
    uint segment = faceVertexId / 3;
    uint corner = faceVertexId % 3;
    float3 baseNormal = float3(0.0, 0.0, -1.0);
    if (corner == 0)
    {
        if (isBase)
            return makeVertex(float3(0.0, 0.0, 0.0), baseNormal);
        float2 radialDirection = normalize(ringPoint(segment, 0.0).xy + ringPoint(segment + 1, 0.0).xy);
        return makeVertex(float3(0.0, 0.0, 1.0), float3(radialDirection, 1.0));
    }
    float3 position = ringPoint(segment + corner - 1, 0.0);
    return makeVertex(position, isBase ? baseNormal : float3(position.xy, 1.0));
}

float3 rectVertex(uint corner, float2 minCorner, float2 maxCorner)
{
    float x = (corner == 1 || corner == 4 || corner == 5) ? maxCorner.x : minCorner.x;
    float y = (corner == 2 || corner == 3 || corner == 5) ? maxCorner.y : minCorner.y;
    return float3(x, y, 0.0);
}

static const float kFrameThickness = 0.08;
static const uint kQuadFrameVertexCount = 24;

// 单位方片(x、y 从 0 到 1, 在 z=0 平面上): 前 kQuadFrameVertexCount 个顶点是向内的四条边框矩形, 其后 6 个是缩进后的内部
float3 quadVertex(uint vertexId)
{
    if (vertexId >= kQuadFrameVertexCount)
        return rectVertex(vertexId - kQuadFrameVertexCount, float2(kFrameThickness, kFrameThickness), float2(1.0 - kFrameThickness, 1.0 - kFrameThickness));

    uint strip = vertexId / 6;
    uint corner = vertexId % 6;
    if (strip == 0)
        return rectVertex(corner, float2(0.0, 0.0), float2(1.0, kFrameThickness));
    if (strip == 1)
        return rectVertex(corner, float2(0.0, 1.0 - kFrameThickness), float2(1.0, 1.0));
    if (strip == 2)
        return rectVertex(corner, float2(0.0, kFrameThickness), float2(kFrameThickness, 1.0 - kFrameThickness));
    return rectVertex(corner, float2(1.0 - kFrameThickness, kFrameThickness), float2(1.0, 1.0 - kFrameThickness));
}

// 单位立方体: 每个轴从 -1 到 1
GizmoVertex cubeVertex(uint vertexId)
{
    uint face = vertexId / 6;
    uint corner = vertexId % 6;
    float u = (corner == 1 || corner == 4 || corner == 5) ? 1.0 : -1.0;
    float v = (corner == 2 || corner == 3 || corner == 5) ? 1.0 : -1.0;
    float faceSign = (face % 2 == 0) ? 1.0 : -1.0;
    uint axis = face / 2;
    if (axis == 0)
        return makeVertex(float3(faceSign, u, v), float3(faceSign, 0.0, 0.0));
    if (axis == 1)
        return makeVertex(float3(u, faceSign, v), float3(0.0, faceSign, 0.0));
    return makeVertex(float3(u, v, faceSign), float3(0.0, 0.0, faceSign));
}

static const uint kArcSegments = 96;
static const float kArcInnerRatio = 48.0 / 56.0;

// angleRange 是弧度, 角度从 +X 转到 +Y, 把 [x, y] 均分成 kArcSegments 段
float3 arcPoint(uint segment, float radius, float2 angleRange)
{
    float angle = lerp(angleRange.x, angleRange.y, float(segment) / float(kArcSegments));
    return float3(cos(angle) * radius, sin(angle) * radius, 0.0);
}

// 单位圆环: radiusRange 是内外半径(相对外半径 1)
float3 arcBandVertex(uint vertexId, float2 angleRange, float2 radiusRange)
{
    uint segment = vertexId / 6;
    uint corner = vertexId % 6;
    uint nextSegment = (corner == 1 || corner == 4 || corner == 5) ? 1 : 0;
    float radius = (corner == 2 || corner == 3 || corner == 5) ? radiusRange.y : radiusRange.x;
    return arcPoint(segment + nextSegment, radius, angleRange);
}

// 单位扇形: 半径 kArcInnerRatio
float3 arcFillVertex(uint vertexId, float2 angleRange)
{
    uint segment = vertexId / 3;
    uint corner = vertexId % 3;
    if (corner == 0)
        return float3(0.0, 0.0, 0.0);
    return arcPoint(segment + corner - 1, kArcInnerRatio, angleRange);
}

static const uint kSphereSides = 10;
static const uint kSphereRings = 5;

// 单位球: 半径 1, 极轴沿 +Z, 切分数照 UE 平移 gizmo 屏幕手柄的 DrawSphere(10 边 5 环)
GizmoVertex sphereVertex(uint vertexId)
{
    uint cell = vertexId / 6;
    uint corner = vertexId % 6;
    uint side = cell / kSphereRings + ((corner == 1 || corner == 4 || corner == 5) ? 1 : 0);
    uint ring = cell % kSphereRings + ((corner == 2 || corner == 3 || corner == 5) ? 1 : 0);
    float polar = 3.14159265359 * float(ring) / float(kSphereRings);
    float azimuth = 6.28318530718 * float(side) / float(kSphereSides);
    float3 position = float3(sin(polar) * cos(azimuth), sin(polar) * sin(azimuth), cos(polar));
    return makeVertex(position, position);
}

struct VaryingsGizmoSolid
{
    float4 svPosition : SV_Position;
    float4 color : COLOR0;
    float3 viewPosition : TEXCOORD0;
    float3 viewNormal : TEXCOORD1;
};

// 片元入口要把 flat 成员单独声明成参数, 原因见 Material/Opaque.slang 里同名位置的注释
struct GizmoStageOutput
{
    VaryingsGizmoSolid varyings;
    nointerpolation uint lit : TEXCOORD2;
    nointerpolation uint overlay : TEXCOORD3;
};

[shader("vertex")]
GizmoStageOutput VertexMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    GizmoSolidInstance instance = gInstances[kPushConstants.instanceOffset + instanceId];
    GizmoVertex vertex;
    if (kPushConstants.shape == 0)
        vertex = cylinderVertex(vertexId);
    else if (kPushConstants.shape == 1)
        vertex = coneVertex(vertexId);
    else if (kPushConstants.shape == 2)
        vertex = makeVertex(quadVertex(vertexId), float3(0.0, 0.0, 1.0));
    else if (kPushConstants.shape == 3)
        vertex = cubeVertex(vertexId);
    else if (kPushConstants.shape == 4)
        vertex = makeVertex(arcBandVertex(vertexId, instance.arcParams.xy, instance.arcParams.zw), float3(0.0, 0.0, 1.0));
    else if (kPushConstants.shape == 5)
        vertex = makeVertex(arcFillVertex(vertexId, instance.arcParams.xy), float3(0.0, 0.0, 1.0));
    else
        vertex = sphereVertex(vertexId);

    // objectToView 的前三行是局部坐标轴在观察空间里的像, 余子式矩阵作用在法线上等价于逆转置
    float3 axisX = instance.objectToView[0].xyz;
    float3 axisY = instance.objectToView[1].xyz;
    float3 axisZ = instance.objectToView[2].xyz;
    float handedness = dot(axisX, cross(axisY, axisZ)) < 0.0 ? -1.0 : 1.0;

    GizmoStageOutput output;
    output.varyings.svPosition = mul(float4(vertex.position, 1.0), instance.objectToClip);
    if (kPushConstants.depthReset != 0)
        output.varyings.svPosition.z = 0.0;
    output.varyings.viewPosition = mul(float4(vertex.position, 1.0), instance.objectToView).xyz;
    output.varyings.viewNormal = handedness * (vertex.normal.x * cross(axisY, axisZ) + vertex.normal.y * cross(axisZ, axisX) + vertex.normal.z * cross(axisX, axisY));
    output.lit = (kPushConstants.shape == 0 || kPushConstants.shape == 1 || kPushConstants.shape == 3 || kPushConstants.shape == 6) ? 1 : 0;
    output.overlay = kPushConstants.overlay;
    output.varyings.color = instance.color;
    if (kPushConstants.shape == 2 && vertexId < kQuadFrameVertexCount)
        output.varyings.color.a = 1.0;
    return output;
}

static const float kOccludedDitheringPatternSize = 2.0;
static const float kOccludedDithering = 0.8;
static const float kOccludedBrightness = 0.7;
static const float kDepthMaskRelativeFade = 0.005;

[shader("fragment")]
float4 FragmentMain(in VaryingsGizmoSolid input, nointerpolation uint lit : TEXCOORD2, nointerpolation uint overlay : TEXCOORD3) : SV_Target
{
    // 叠加层不参与遮挡点阵, 视作始终可见
    float depthMask = 1.0;
    if (overlay == 0)
    {
        float sceneDeviceZ = SceneDepthImage[uint2(input.svPosition.xy)].r;
        depthMask = saturate(1.0 - (sceneDeviceZ - input.svPosition.z) / (input.svPosition.z * kDepthMaskRelativeFade));
    }

    float2 pixelPosition = floor(input.svPosition.xy);
    float patternMask = fmod(
        floor(pixelPosition.x / kOccludedDitheringPatternSize) + floor(pixelPosition.y / kOccludedDitheringPatternSize),
        2.0) * kOccludedBrightness;
    float lowContrastPatternMask = lerp(1.0 - kOccludedDithering, 1.0, patternMask);
    float hiddenMask = lerp(kOccludedBrightness, 1.0, depthMask);
    float darkenMask = lerp(lowContrastPatternMask, 1.0, depthMask);

    float4 color = input.color;
    if (lit != 0)
    {
        // 材质是双面的, 背面法线翻转后的点积等价于取绝对值
        float facing = saturate(abs(dot(normalize(input.viewNormal), normalize(-input.viewPosition))));
        color.rgb *= lerp(0.5, 1.0, facing) + 0.5 * pow(facing, 20.0);
    }
    color.rgb = pow(color.rgb, 1.0 / 2.2);
    color.rgb *= darkenMask * hiddenMask;
    return color;
}
