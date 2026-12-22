// DAG 遍历: 从根组开始, 每层一趟 dispatch(第一趟发根组, 是 CPU 端直接 dispatch——根组数量
// 构建时就知道; 之后每趟用上一趟写出的 indirect args, 见 ClusterVisualizePass.cpp)。通过屏幕
// 空间误差阈值测试的组, 把它拥有的 cluster(ownCluster 区间)追加进 SelectedClusters; 没通过
// (需要展开细节)的组, 把它的孩子组(childGroup 区间)追加进下一趟的候选列表。
//
// 每个候选的输出数量是变长的(一组可能产出 1~4 个兄弟 cluster、展开出几个到 kTargetGroupSize
// 个孩子组), 不是 ClusterCull.slang 那种"每三角形固定 3 个槽位"——那边用的 wave-ballot 前缀和
// 压缩不直接适用变长情况, 这里退化成更简单的"每个输出项一次原子自增", 用 group 数量小
// (通常几百到几千)换实现简单, 不是遗漏了优化。

struct ViewData
{
    float4x4 worldToView;
    float4x4 viewToClip;
    // 上一帧的同名矩阵。第一趟遮挡测试打的是上一帧建的 HZB, 必须用上一帧的矩阵投影才能对上
    // 那张深度图里几何的位置(场景是静态几何, 所以这个对应关系是精确的); 用当前帧矩阵去采上
    // 一帧 HZB, 相机一动就误剔。
    float4x4 prevWorldToView;
    float4x4 prevViewToClip;
    float4 viewport; // x,y=偏移(未用), z=宽度(未用), w=高度(像素), 跟 setViewportAndScissor 同一个约定
};
[[vk::binding(0, 0)]]
ConstantBuffer<ViewData> ViewDataBuffer;

struct GroupData
{
    float4 lodBounds;      // xyz=球心, w=半径(误差球, 选 LOD 用)
    float4 sphereBounds;   // xyz=球心, w=半径(整棵子树的空间包围球, 剔除用)
    float lodError;
    uint ownClusterOffset;
    uint ownClusterCount; // 进 nodes/ClusterData
    uint childGroupOffset;
    uint childGroupCount; // 进 GroupChildIndices; 0 表示叶子组
};
[[vk::binding(1, 0)]]
StructuredBuffer<GroupData> GroupDataBuffer;

// 跟 ClusterCull.slang/ClusterVisualize.slang 共用的那一份 per-cluster 数据, 这里只读 parentLOD*。
struct ClusterData
{
    float4 sphereBounds;
    float4 coneAxisCutoff;
    float4 parentLODBounds; // 收养这个 cluster 的组的误差球
    uint vertexOffset;
    uint triangleCount;
    uint level;
    float parentLODError; // 收养这个 cluster 的组的 lodError
};
[[vk::binding(2, 0)]]
StructuredBuffer<ClusterData> ClusterDataBuffer;

// 组是 DAG 不是树, 一个组可以是多个组的孩子, 孩子在 GroupDataBuffer 里不可能对每个父组都连续——
// childGroupOffset/Count 指的是这张表里的一段区间, 表里的值才是 GroupDataBuffer 的下标。
[[vk::binding(3, 0)]]
StructuredBuffer<uint> GroupChildIndices;

[[vk::binding(4, 0)]]
StructuredBuffer<uint> CandidateGroups;
[[vk::binding(5, 0)]]
StructuredBuffer<uint> CandidateCount; // [0] = 这一趟候选的真实数量(不是线程组数)

[[vk::binding(6, 0)]]
RWStructuredBuffer<uint> NextCandidateGroups;

[[vk::binding(7, 0)]]
RWStructuredBuffer<uint> SelectedClusters;
[[vk::binding(8, 0)]]
RWStructuredBuffer<Atomic<uint>> SelectedClusterCount;

// 每组一个标记, 每帧清零: 同一层里两个都判定为"太粗"的父组会把同一个孩子组各压一次候选,
// 不抢这个标记的话这个组会被处理两遍、它的 cluster 也就被选中两遍。
[[vk::binding(9, 0)]]
RWStructuredBuffer<Atomic<uint>> GroupVisited;

// 遮挡剔除用的深度金字塔, R = Furthest(reversed-Z 下的 min)。整数坐标 Load, 不需要采样器。
[[vk::binding(10, 0)]]
Texture2D<float> HZB;

// 第一趟被 HZB 判定遮挡的组: 不下沉、不选 cluster, 记在这里, 等本帧真实几何建出 HZB 之后由
// 第二趟重测。第二趟自己不再产出 pending(那时的判定已经基于本帧几何, 是最终结论)。
[[vk::binding(11, 0)]]
RWStructuredBuffer<uint> PendingGroups;
[[vk::binding(12, 0)]]
RWStructuredBuffer<Atomic<uint>> PendingGroupCount;

// 下一层的 dispatchIndirect 参数, 乒乓两份, 每槽布局 = [groupCountX, groupCountY, groupCountZ,
// totalCount]。本 dispatch 读"当前"args(绑成 CandidateCount 读 totalCount)、写"下一层"的槽:
// totalCount 用 Atomic.add 领下标、groupCountX 用 Atomic.max 收敛成 ceil(total/threads)。
// 因为 total 单调递增, max(ceil(partial)) == ceil(final), 不需要 grid sync —— 跟 UE
// NaniteHierarchyTraversal.ush 的 NODES 分支同一个做法。y/z 初值恒为 1(dispatchIndirect 会读)。
[[vk::binding(13, 0)]]
RWStructuredBuffer<Atomic<uint>> NextLevelArgs;
// cull compute 的 dispatchIndirect 参数(groupCountX 用 Atomic.max 收敛成 ceil(选中数*128/256),
// y/z 初值恒为 1)。第一趟遍历写 cull1, 第一趟剔除 + 第二趟遍历写 cull2。
[[vk::binding(14, 0)]]
RWStructuredBuffer<Atomic<uint>> CullArgs;

static const uint kTraversalFlagFirstPass = 1u << 0;
static const uint kTraversalFlagOcclusionEnabled = 1u << 1;

struct PushConstants
{
    float maxPixelsPerEdge;
    float2 hzbUvFactor;  // 屏幕 UV -> HZB UV 的缩放(HZB mip0 是 bit_ceil(屏幕尺寸)/2, 比屏幕大一圈)
    uint2 hzbBaseExtent; // mip0 尺寸, 必然是 2 的幂
    uint hzbMipCount;
    uint flags;
    // CandidateCount 里"这一趟候选真实数量"所在的下标: 第 0 层是种子计数 buffer(单元素, 下标 0),
    // 第 k>=1 层绑的是第 k-1 层写出的 args, 计数在槽 k*4+3。
    uint srcCountIndex;
    // NextLevelArgs 里本层要写的槽起始下标 = (level+1)*4。
    uint dstArgsBase;
};
[[vk::push_constant]]
PushConstants kPushConstants;

// ClusterCull.slang 的每 cluster 三角形上限, 也是 cull dispatch 线程数的乘数(必须与 C++ 侧
// ClusterVisualizePass.cpp 的 kMaxTrianglesPerCluster 保持一致)。
static const uint kMaxTrianglesPerCluster = 128u;
// cull dispatch 的线程组大小, 必须与 ClusterCull.slang 的 GROUP_THREAD_COUNT / C++ 的
// kCullGroupThreadCount 一致。
static const uint kCullGroupThreadCount = 256u;

// worldToView 是 glm::lookAt 产出的刚体变换(R 正交 + 平移 T, 无缩放), 按
// SLANG_MATRIX_LAYOUT_ROW_MAJOR 原样搬进来的字节数学上等于 GLM 矩阵转置——worldToView[0..2]
// 这三行读出来正好是 R^T(R 的列), worldToView[3] 是 T = -R·eye。eye = -R^T·T, R 正交,
// 求逆退化成转置(不是通用矩阵求逆); 已用 numpy 脚本核对过(误差 1e-16), 跟 ClusterCull.slang
// 同一份推导, 这里复制一份是因为 slang 编译单元不共享全局函数, 没有共享头文件基础设施。
float3 extractCameraPositionWS(float4x4 worldToView)
{
    const float3 translation = worldToView[3].xyz;
    return -float3(
        dot(worldToView[0].xyz, translation),
        dot(worldToView[1].xyz, translation),
        dot(worldToView[2].xyz, translation)
    );
}

// 跟 ClusterCull.slang::isClusterVisible 逐行相同(slang 编译单元不共享全局函数, 这个 demo 没有
// 共享头文件基础设施, 跟 extractCameraPositionWS 复制两份是同一个先例)。推导和 verify_frustum.py
// 的核对记录见那边的注释。
bool isSphereVisible(float4 boundsCenterAndRadius, in ViewData viewData)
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

// HZB 遮挡测试。返回 true 表示这个球在 HZB 看来被完全挡住了。
//
// 投影球 AABB 用的是 Mara & McGuire 2013 的闭式解(UE、Zeux 的 niagara 都是这个): 相机到球的
// 两条切线的 x/z、y/z 比就是投影 AABB 的边界。已用 numpy 对着独立推导(对 xz 平面圆作切线,
// tan(theta±alpha))核过 17.5 万样本, 最大绝对差 6.3e-11; 同一份核对也确认 cz >= r + nearPlane
// 这个前置条件足够——满足它的样本里投影范围无界(切线转到相机平面之后)的个数为 0。
//
// 判据 `ndcZ < minF` 的推导: HZB texel 的值是"这个 texel 里最远的已绘制表面深度 F", 比 F 还远
// 的必然被挡住。要整个 AABB 都被挡住就得 4 个 texel 全成立, 即 ndcZ < min(F)。而金字塔本身就是
// min-of-min 归约, 采粗 mip 天然等于对它覆盖范围取 min, 不需要额外循环。
bool isSphereOccluded(float4 boundsWS, float4x4 worldToView, float4x4 viewToClip)
{
    const float4 viewPos = mul(float4(boundsWS.xyz, 1.0), worldToView);
    const float r = boundsWS.w;
    const float cx = viewPos.x;
    const float cy = viewPos.y;
    const float cz = -viewPos.z; // 闭式解按 +z 朝前的约定写, 本引擎是 -z 朝前
    const float nearPlane = viewToClip[3][2];

    // 球跨近平面时投影无界, 闭式不成立 —— 当作没被遮挡(保守)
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

    // NDC -> 屏幕 UV -> HZB UV, 跟 Shader/Common/HZBTrace.slang::setupHZBTraceRay 同一个换算
    // (y 轴翻转所以 min/max 互换), 再乘 hzbUvFactor 收缩到 HZB 实际覆盖屏幕的那一块。
    float2 uvMin = float2(minNdcX * 0.5 + 0.5, maxNdcY * -0.5 + 0.5) * kPushConstants.hzbUvFactor;
    float2 uvMax = float2(maxNdcX * 0.5 + 0.5, minNdcY * -0.5 + 0.5) * kPushConstants.hzbUvFactor;
    uvMin = clamp(uvMin, float2(0.0), kPushConstants.hzbUvFactor);
    uvMax = clamp(uvMax, float2(0.0), kPushConstants.hzbUvFactor);

    // 选到"AABB 在这一级不超过一个 texel"的 mip, 这样四角的 4 个 texel 必然盖住它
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

    // 球上离相机最近那一点的 NDC 深度。makePerspectiveMatrix 是 reversed-Z 无限远:
    // clip.z = nearPlane, clip.w = -viewZ, 所以 ndcZ = nearPlane / cz。numpy 核对漏出量恒为 0。
    const float ndcZNearest = nearPlane / (cz - r);
    return ndcZNearest < minFurthest;
}

// 世界空间长度 L 在距离 d 处的投影像素数, 小角度近似: 张角 ≈ L/d 弧度, 乘"每弧度多少像素"
// (viewport.w / (2*tanHalfFovY))。d 必须是相机到球面最近点的距离而不是球心距: lodBounds 沿 DAG
// 向上是包含关系, 只有最近点距离在包含关系下单调, 换成球心距会让隔一级的两个 cluster 的
// [lodError, parentLODError) 区间出现交集, 同一块表面上两级几何同时画出来。
// 下限 1e-4 兜住相机进到球内的情况(投影值爆大 → 判定为太粗 → 继续下沉)。
float projectErrorToPixels(float worldError, float4 boundsWS, float3 cameraPositionWS, float tanHalfFovY, float viewportHeight)
{
    const float d = max(length(boundsWS.xyz - cameraPositionWS) - boundsWS.w, 1e-4);
    return worldError * viewportHeight / (2.0 * d * tanHalfFovY);
}

#define GROUP_THREAD_COUNT 256

[shader("compute")]
[numthreads(GROUP_THREAD_COUNT, 1, 1)]
void ComputeMain(uint3 globalID : SV_DispatchThreadID)
{
    const uint slot = globalID.x;
    if (slot >= CandidateCount[kPushConstants.srcCountIndex])
        return;

    const uint groupIndex = CandidateGroups[slot];
    const GroupData group = GroupDataBuffer[groupIndex];
    const ViewData viewData = ViewDataBuffer;

    // 视锥剔除整棵子树: 结论只取决于相机, 不随遮挡两趟变化, 所以剔掉就是剔掉, 不进 pending。
    if (!isSphereVisible(group.sphereBounds, viewData))
        return;

    const bool isFirstPass = (kPushConstants.flags & kTraversalFlagFirstPass) != 0;
    if ((kPushConstants.flags & kTraversalFlagOcclusionEnabled) != 0)
    {
        const float4x4 occWorldToView = isFirstPass ? viewData.prevWorldToView : viewData.worldToView;
        const float4x4 occViewToClip = isFirstPass ? viewData.prevViewToClip : viewData.viewToClip;
        if (isSphereOccluded(group.sphereBounds, occWorldToView, occViewToClip))
        {
            // 注意这里不认领 GroupVisited: 这个组还没被真正处理, 第二趟要能接手。重复追加无害,
            // 第二趟的 GroupVisited 会去重。
            if (isFirstPass)
            {
                const uint outSlot = PendingGroupCount[0].add(1);
                PendingGroups[outSlot] = groupIndex;
            }
            return;
        }
    }

    // 认领必须排在遮挡测试之后, 而且 GroupVisited 两趟之间不清零: 一个组可能同时是"被遮挡的 A"
    // 和"可见的 B"的孩子, 第一趟经 B 已经处理过它了, 第二趟从 A 下来必须被这个标记挡住, 否则
    // 重复选中、重复绘制。
    if (GroupVisited[groupIndex].add(1) != 0)
        return;

    const float3 cameraPositionWS = extractCameraPositionWS(viewData.worldToView);
    const float tanHalfFovY = 1.0 / viewData.viewToClip[1][1];

    // 这组自己够不够细, 同时也是"这组产出的每个 cluster 的 LOD 区间下界"——同一组产出的
    // cluster 共享这一个下界。
    const bool isFine = projectErrorToPixels(group.lodError, group.lodBounds, cameraPositionWS, tanHalfFovY, viewData.viewport.w) <= kPushConstants.maxPixelsPerEdge;

    if (!isFine && group.childGroupCount != 0)
    {
        for (uint i = 0; i < group.childGroupCount; ++i)
        {
            // 追加子节点, 同时把"下一层有多少个候选"(= 下一层 dispatch 的线程槽数)在 dispatch
            // 内部收敛到下一层的 args 槽: totalCount 原子自增领下标, groupCountX 取 ceil(total/
            // GROUP_THREAD_COUNT) 的最大值。total 单调递增, 所以 max 出来的就是最终 ceil, 不需要
            // grid sync(照 UE NaniteHierarchyTraversal.ush 的 NODES 分支)。
            const uint outSlot = NextLevelArgs[kPushConstants.dstArgsBase + 3u].add(1);
            NextCandidateGroups[outSlot] = GroupChildIndices[group.childGroupOffset + i];
            const uint groupCount = (outSlot + GROUP_THREAD_COUNT) / GROUP_THREAD_COUNT;
            NextLevelArgs[kPushConstants.dstArgsBase + 0u].max(groupCount);
        }
        return;
    }

    // 区间上界逐 cluster 判定: 同一组产出的兄弟 cluster 会被下一轮的分组拆到不同的父组里去,
    // 各自的"替换者"不是同一个组, 上界也就不是同一个值。上界用收养组自己的误差球算, 跟收养组
    // 自测 isFine 时用的完全是同一对(误差, 误差球), 两边的判定边界因此严格重合, 不会出现
    // 父子同时被选中的重叠或者两边都不选的空洞。
    for (uint i = 0; i < group.ownClusterCount; ++i)
    {
        const uint clusterIndex = group.ownClusterOffset + i;
        const ClusterData cluster = ClusterDataBuffer[clusterIndex];
        const bool parentIsFine = projectErrorToPixels(cluster.parentLODError, cluster.parentLODBounds, cameraPositionWS, tanHalfFovY, viewData.viewport.w) <= kPushConstants.maxPixelsPerEdge;
        if (parentIsFine)
            continue;

        const uint outSlot = SelectedClusterCount[0].add(1);
        SelectedClusters[outSlot] = clusterIndex;
        // 同步收敛 cull dispatch 的 groupCountX = ceil(选中数 * kMaxTrianglesPerCluster /
        // kCullGroupThreadCount), 让 addCullPass 不需要单独的 setup pass。选中数单调递增,
        // 取 max 即最终值。(outSlot+1) 是本次追加后的选中数。
        const uint cullGroupCount = ((outSlot + 1u) * kMaxTrianglesPerCluster + kCullGroupThreadCount - 1u) / kCullGroupThreadCount;
        CullArgs[0u].max(cullGroupCount);
    }
}
