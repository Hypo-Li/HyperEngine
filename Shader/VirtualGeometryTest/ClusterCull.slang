// 对 GroupTraversal.slang 选出来的 cluster(SelectedClusters)做视锥+背面剔除, 通过的展开成
// 三角形写进压缩表 + GPU stream compaction, 照抄 Shader/GSplat2/Culling.slang 的 wave-ballot
// 压缩算法(WaveActiveBallot 分 wave 前缀和, 组内再串行前缀和, 每组只做一次原子操作)。
// 压缩结果是一份 CompactedVertexSourceIndex, ClusterVisualize.slang 的顶点着色器靠它反查
// 原始顶点, 最终整个可见集合只用一条 drawIndirect(drawCount=1) 画完——不是"每 cluster 一条
// 命令", 参照的是 UE Nanite 硬件光栅路径"剔除后只发一条 DrawPrimitiveIndirect"的做法
// (NaniteCullRaster.cpp:3667)。
//
// dispatch 规模是 selectedClusterCount * kMaxTriangles(不是选中 cluster 的真实三角形总数)——
// 每个 cluster 固定占 kMaxTriangles 个线程槽位, 三角形数不满的 cluster 多出来的线程直接跳过,
// 换来不需要额外一趟前缀和把"每个 cluster 到底几个三角形"摊平成连续线程范围, 用少量浪费线程
// (最多浪费 4/128 ≈ 3%)换实现简单。

struct ViewData
{
    float4x4 worldToView;
    float4x4 viewToClip;
    // 上一帧的同名矩阵, 第一趟遮挡测试用, 理由见 GroupTraversal.slang 同一处注释
    float4x4 prevWorldToView;
    float4x4 prevViewToClip;
    float4 viewport; // 跟 GroupTraversal.slang/ClusterVisualize.slang 共用同一份 C++ 端布局, 这里不用
};
[[vk::binding(0, 0)]]
ConstantBuffer<ViewData> ViewDataBuffer;

struct ClusterData
{
    float4 sphereBounds;    // xyz=世界空间包围球球心, w=半径(Ritter 1990, 见 ClusterBuilder.cpp)
    float4 coneAxisCutoff;  // xyz=归一化法锥轴, w=cutoff=cos(half-angle)
    float4 parentLODBounds; // 选 LOD 用, 见 GroupTraversal.slang, 这里不用
    uint vertexOffset;      // 这个 cluster 第一个顶点的全局序号
    uint triangleCount;
    uint level;
    float parentLODError;
};
[[vk::binding(1, 0)]]
StructuredBuffer<ClusterData> ClusterDataBuffer;

[[vk::binding(2, 0)]]
StructuredBuffer<uint> SelectedClusters;
[[vk::binding(3, 0)]]
StructuredBuffer<uint> SelectedClusterCount; // [0] = 真实选中数(不是线程组数)

[[vk::binding(4, 0)]]
RWStructuredBuffer<uint> CompactedVertexSourceIndex;

struct DrawIndirectCommandAtomic
{
    Atomic<uint> vertexCount;
    uint instanceCount;
    uint firstVertex;
    uint firstInstance;
};
[[vk::binding(5, 0)]]
RWStructuredBuffer<DrawIndirectCommandAtomic> ClusterDrawArgs;

[[vk::binding(6, 0)]]
RWStructuredBuffer<Atomic<uint>> VisibleClusterCounter;

// 遮挡剔除用的深度金字塔, R = Furthest(reversed-Z 下的 min)。整数坐标 Load, 不需要采样器。
[[vk::binding(7, 0)]]
Texture2D<float> HZB;

// 第一趟被 HZB 判掉的 cluster 记在这里, 等本帧几何建出 HZB 之后由第二趟重测。第二趟的输入
// 就是这个 buffer(第二趟遍历新选出来的 cluster 也直接追加进同一个 buffer 同一个计数器, 性质
// 相同: 都是"还需要拿新 HZB 测一次"的 cluster), 所以第二趟自己不再产出 pending。
[[vk::binding(8, 0)]]
RWStructuredBuffer<uint> PendingClusters;
[[vk::binding(9, 0)]]
RWStructuredBuffer<Atomic<uint>> PendingClusterCount;

// 第二趟剔除(cull2)的 dispatchIndirect 参数。第一趟剔除往 PendingClusters 追加被遮挡 cluster 时
// 顺带用 Atomic.max 收敛 groupCountX = ceil(pending 数 * 128 / 256), 这样 addCullPass 不需要
// 单独的 setup pass(第二趟遍历追加 pending 时也会更新同一个 buffer)。
[[vk::binding(10, 0)]]
RWStructuredBuffer<Atomic<uint>> CullArgs;

static const uint kCullFlagFirstPass = 1u << 0;
static const uint kCullFlagOcclusionEnabled = 1u << 1;

struct PushConstants
{
    uint maxTrianglesPerCluster;
    float2 hzbUvFactor;
    uint2 hzbBaseExtent;
    uint hzbMipCount;
    uint flags;
};
[[vk::push_constant]]
PushConstants kPushConstants;

#define GROUP_THREAD_COUNT 256
#define MIN_WAVE_LANE_COUNT 32
#define MAX_GROUP_WAVE_COUNT (GROUP_THREAD_COUNT / MIN_WAVE_LANE_COUNT)

groupshared uint gWaveCount[MAX_GROUP_WAVE_COUNT];
groupshared uint gWaveOffset[MAX_GROUP_WAVE_COUNT];
groupshared uint gGroupBaseOffset;

// 视锥 5 面(近 + 上下左右, 无限远平面不需要远面)的球体测试, 直接在 view space 里构造平面
// 法线。tanHalfFov/nearPlane 从 viewToClip 矩阵里现抠, 不用 CPU 端另外传一份——
// viewToClip[0][0]/[1][1] 是 1/tanHalfFov, [3][2] 是 nearPlane, 跟 GSplat2/GSplat.slang
// (focal length 换算)、Reflection/ReflectionTrace.slang:345([3][2] 当近平面距离用)是
// 同一个已验证过的矩阵布局, 不是新引入的假设。公式已用数值脚本核对过(verify_frustum.py):
// 相机在 view space 看向 -Z, 右方向为 +X, 上方向为 +Y。
bool isClusterVisible(float4 boundsCenterAndRadius, in ViewData viewData)
{
    const float3 center = boundsCenterAndRadius.xyz;
    const float radius = boundsCenterAndRadius.w;

    const float4 viewSpace = mul(float4(center, 1.0), viewData.worldToView);
    const float3 p = viewSpace.xyz;

    const float tanHalfFovX = 1.0 / viewData.viewToClip[0][0];
    const float tanHalfFovY = 1.0 / viewData.viewToClip[1][1];
    const float nearPlane = viewData.viewToClip[3][2];

    const float distance = -p.z;
    if (distance + radius < nearPlane)
        return false;

    const float3 nRight = normalize(cross(float3(0, 1, 0), float3(tanHalfFovX, 0, -1)));
    if (dot(nRight, p) < -radius)
        return false;

    const float3 nLeft = normalize(cross(float3(-tanHalfFovX, 0, -1), float3(0, 1, 0)));
    if (dot(nLeft, p) < -radius)
        return false;

    const float3 nTop = normalize(cross(float3(0, tanHalfFovY, -1), float3(1, 0, 0)));
    if (dot(nTop, p) < -radius)
        return false;

    const float3 nBottom = normalize(cross(float3(1, 0, 0), float3(0, -tanHalfFovY, -1)));
    if (dot(nBottom, p) < -radius)
        return false;

    return true;
}

// HZB 遮挡测试, 跟 GroupTraversal.slang::isSphereOccluded 逐行相同(slang 编译单元不共享全局
// 函数, 跟 extractCameraPositionWS 复制两份是同一个先例)。闭式解的出处、numpy 核对结果、判据
// 推导都见那边的注释。
bool isSphereOccluded(float4 boundsWS, float4x4 worldToView, float4x4 viewToClip)
{
    const float4 viewPos = mul(float4(boundsWS.xyz, 1.0), worldToView);
    const float r = boundsWS.w;
    const float cx = viewPos.x;
    const float cy = viewPos.y;
    const float cz = -viewPos.z;
    const float nearPlane = viewToClip[3][2];

    if (cz < r + nearPlane)
        return false;

    const float3 cr = float3(cx, cy, cz) * r;
    const float czr2 = cz * cz - r * r;

    const float vx = sqrt(cx * cx + czr2);
    const float minNdcX = (vx * cx - cr.z) / (vx * cz + cr.x) * viewToClip[0][0];
    const float maxNdcX = (vx * cx + cr.z) / (vx * cz - cr.x) * viewToClip[0][0];

    const float vy = sqrt(cy * cy + czr2);
    const float minNdcY = (vy * cy - cr.z) / (vy * cz + cr.y) * viewToClip[1][1];
    const float maxNdcY = (vy * cy + cr.z) / (vy * cz - cr.y) * viewToClip[1][1];

    float2 uvMin = float2(minNdcX * 0.5 + 0.5, maxNdcY * -0.5 + 0.5) * kPushConstants.hzbUvFactor;
    float2 uvMax = float2(maxNdcX * 0.5 + 0.5, minNdcY * -0.5 + 0.5) * kPushConstants.hzbUvFactor;
    uvMin = clamp(uvMin, float2(0.0), kPushConstants.hzbUvFactor);
    uvMax = clamp(uvMax, float2(0.0), kPushConstants.hzbUvFactor);

    const float2 sizeInTexels = (uvMax - uvMin) * float2(kPushConstants.hzbBaseExtent);
    const float maxSide = max(sizeInTexels.x, sizeInTexels.y);
    const uint mip = min(uint(max(ceil(log2(max(maxSide, 1e-6))), 0.0)), kPushConstants.hzbMipCount - 1u);

    const int2 mipExtent = int2(max(kPushConstants.hzbBaseExtent >> mip, uint2(1u)));
    const int2 c0 = clamp(int2(uvMin * float2(mipExtent)), int2(0), mipExtent - 1);
    const int2 c1 = clamp(int2(uvMax * float2(mipExtent)), int2(0), mipExtent - 1);

    const float f00 = HZB.Load(int3(c0.x, c0.y, mip));
    const float f10 = HZB.Load(int3(c1.x, c0.y, mip));
    const float f01 = HZB.Load(int3(c0.x, c1.y, mip));
    const float f11 = HZB.Load(int3(c1.x, c1.y, mip));
    const float minFurthest = min(min(f00, f10), min(f01, f11));

    return (nearPlane / (cz - r)) < minFurthest;
}

// worldToView 是 glm::lookAt 产出的刚体变换(R 正交 + 平移 T, 无缩放), 按
// SLANG_MATRIX_LAYOUT_ROW_MAJOR 原样搬进来的字节数学上等于 GLM 矩阵转置——worldToView[0..2]
// 这三行读出来正好是 R^T(R 的列), worldToView[3] 是 T = -R·eye。eye = -R^T·T, R 正交,
// 求逆退化成转置(不是通用矩阵求逆); 已用 numpy 脚本核对过(误差 1e-16)。这个 demo 没有大世界
// 场景那套相机相对坐标系(cameraOrigin 单独用 double 存), worldToView 本身就带着精确的
// 相机位置信息, 不需要 CPU 端另传一份。
float3 extractCameraPositionWS(float4x4 worldToView)
{
    const float3 translation = worldToView[3].xyz;
    return -float3(
        dot(worldToView[0].xyz, translation),
        dot(worldToView[1].xyz, translation),
        dot(worldToView[2].xyz, translation)
    );
}

// 用已有的包围球(Ritter 1990, 见 ClusterBuilder.cpp)代替 meshoptimizer 自己算的球心/半径——
// 该公式只要求球包住簇内所有顶点, 不要求是最紧的球, 数学上依然保守(meshoptimizer.h:780-787,
// 无奇异点版本), 因此不需要额外存一份 cone apex。
bool isClusterBackfacing(float4 boundsCenterAndRadius, float4 coneAxisAndCutoff, float3 cameraPositionWS)
{
    const float3 toCenter = boundsCenterAndRadius.xyz - cameraPositionWS;
    return dot(toCenter, coneAxisAndCutoff.xyz) >= coneAxisAndCutoff.w * length(toCenter) + boundsCenterAndRadius.w;
}

// 计算 uint4 ballot 中 [0 .. laneIndex-1] 的可见数量
uint prefixFromBallot(uint4 ballot, uint laneIndex)
{
    uint prefix = 0;
    const uint wordIndex = laneIndex / 32;
    const uint bitIndex = laneIndex % 32;

    for (uint w = 0; w < wordIndex; ++w)
        prefix += countbits(ballot[w]);

    const uint mask = (1u << bitIndex) - 1u;
    prefix += countbits(ballot[wordIndex] & mask);

    return prefix;
}

uint countBallot(uint4 ballot)
{
    return countbits(ballot.x) +
           countbits(ballot.y) +
           countbits(ballot.z) +
           countbits(ballot.w);
}

[shader("compute")]
[numthreads(GROUP_THREAD_COUNT, 1, 1)]
void ComputeMain(uint3 globalID : SV_DispatchThreadID, uint groupLocalIndex : SV_GroupIndex)
{
    const uint slot = globalID.x / kPushConstants.maxTrianglesPerCluster;
    const uint localTriangle = globalID.x % kPushConstants.maxTrianglesPerCluster;
    const bool slotInRange = slot < SelectedClusterCount[0];

    uint clusterId = 0;
    uint sourceVertexBase = 0;
    bool visible = false;
    bool isFirstTriangleOfCluster = false;
    if (slotInRange)
    {
        clusterId = SelectedClusters[slot];
        const ClusterData cluster = ClusterDataBuffer[clusterId];
        if (localTriangle < cluster.triangleCount)
        {
            const ViewData viewData = ViewDataBuffer;
            const float3 cameraPositionWS = extractCameraPositionWS(viewData.worldToView);
            visible = isClusterVisible(cluster.sphereBounds, viewData)
                && !isClusterBackfacing(cluster.sphereBounds, cluster.coneAxisCutoff, cameraPositionWS);
            isFirstTriangleOfCluster = (localTriangle == 0);
            sourceVertexBase = cluster.vertexOffset + localTriangle * 3;

            // 视锥/法锥剔掉的直接丢弃(结论不随两趟变化); 只有被遮挡剔掉的才进 pending。
            const bool isFirstPass = (kPushConstants.flags & kCullFlagFirstPass) != 0;
            if (visible && (kPushConstants.flags & kCullFlagOcclusionEnabled) != 0)
            {
                const float4x4 occWorldToView = isFirstPass ? viewData.prevWorldToView : viewData.worldToView;
                const float4x4 occViewToClip = isFirstPass ? viewData.prevViewToClip : viewData.viewToClip;
                if (isSphereOccluded(cluster.sphereBounds, occWorldToView, occViewToClip))
                {
                    visible = false;
                    if (isFirstPass && isFirstTriangleOfCluster)
                    {
                        const uint outSlot = PendingClusterCount[0].add(1);
                        PendingClusters[outSlot] = clusterId;
                        // 同步收敛 cull2 的 groupCountX = ceil(pending 数 * maxTriangles /
                        // GROUP_THREAD_COUNT), 选中数单调递增, max 即最终值。
                        const uint cullGroupCount =
                            ((outSlot + 1u) * kPushConstants.maxTrianglesPerCluster + GROUP_THREAD_COUNT - 1u) / GROUP_THREAD_COUNT;
                        CullArgs[0u].max(cullGroupCount);
                    }
                }
            }
        }
    }

    if (visible && isFirstTriangleOfCluster)
        VisibleClusterCounter[0].add(1);

    const uint4 ballot = WaveActiveBallot(visible);

    const uint laneIndex = WaveGetLaneIndex();
    const uint prefix = prefixFromBallot(ballot, laneIndex);
    const uint waveCount = countBallot(ballot);

    const uint laneCount = WaveGetLaneCount();
    const uint waveID = groupLocalIndex / laneCount;
    if (laneIndex == 0)
        gWaveCount[waveID] = waveCount;

    GroupMemoryBarrierWithGroupSync();

    if (groupLocalIndex == 0)
    {
        uint running = 0;
        const uint groupWaveCount = GROUP_THREAD_COUNT / laneCount;
        for (uint i = 0; i < groupWaveCount; ++i)
        {
            gWaveOffset[i] = running;
            running += gWaveCount[i];
        }

        // 压缩单位是"顶点", 一个可见三角形占 3 个槽位——每组只做一次原子操作(不是每三角形
        // 一次), 跟 GSplat2 Culling.slang 用同一个技巧, 只是这里把 DrawIndirectCommand 的
        // vertexCount 字段当计数器(顶点拉取、非 instanced), 而不是它那边的 instanceCount。
        const uint base = ClusterDrawArgs[0].vertexCount.add(running * 3);
        gGroupBaseOffset = base;
    }

    GroupMemoryBarrierWithGroupSync();

    const uint finalOffset = gGroupBaseOffset + (gWaveOffset[waveID] + prefix) * 3;

    if (visible)
    {
        CompactedVertexSourceIndex[finalOffset + 0] = sourceVertexBase + 0;
        CompactedVertexSourceIndex[finalOffset + 1] = sourceVertexBase + 1;
        CompactedVertexSourceIndex[finalOffset + 2] = sourceVertexBase + 2;
    }
}
