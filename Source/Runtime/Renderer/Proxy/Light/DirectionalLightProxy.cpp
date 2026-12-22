#include <Renderer/Proxy/Light/DirectionalLightProxy.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Core/Math/Matrix.h>

#include <cmath>

namespace hyp
{
    DirectionalLightProxy::DirectionalLightProxy(SceneProxy& sceneProxy, const Desc& desc) :
        LightProxy(sceneProxy, desc.light),
        mDirection(desc.direction),
        mTransitionFraction(desc.transitionFraction),
        mDistanceFadeoutFraction(desc.distanceFadeoutFraction),
        mShadowFilterQuality(desc.shadowFilterQuality),
        mShadowCasterMinScreenRadius(desc.shadowCasterMinScreenRadius),
        mAffectAtmosphere(desc.affectAtmosphere),
        mAtmosphereSunLightIndex(desc.atmosphereSunLightIndex)
    {
        sceneProxy.registerElement(this);
        initLightData(LightType::Directional);

        setShadowParameters(
            desc.cascadeCount,
            desc.cascadeResolution,
            desc.shadowDistance,
            desc.distributionExponent,
            desc.depthBias,
            desc.slopeBias,
            desc.cascadeBiasDistribution
        );
    }

    DirectionalLightProxy::~DirectionalLightProxy() noexcept
    {
        getSceneProxy().unregisterElement(this);
    }

    void DirectionalLightProxy::setDirection(float3 direction) noexcept
    {
        mDirection = direction;
    }

    void DirectionalLightProxy::setShadowParameters(
        uint32_t cascadeCount,
        uint32_t cascadeResolution,
        float shadowDistance,
        float distributionExponent,
        float depthBias,
        float slopeBias,
        float cascadeBiasDistribution
    ) noexcept
    {
        mCascadeCount = std::clamp(cascadeCount, 1u, MaxCascadeCount);
        mCascadeResolution = cascadeResolution;
        mShadowDistance = shadowDistance;
        mDistributionExponent = std::max(distributionExponent, 0.1f);
        mDepthBias = depthBias;
        mSlopeBias = slopeBias;
        mCascadeBiasDistribution = std::clamp(cascadeBiasDistribution, 0.0f, 1.0f);
    }

    // 深度偏移和斜率偏移的基础系数。
    static constexpr float kShadowDepthBias = 10.0f;
    static constexpr float kShadowSlopeScaleDepthBias = 3.0f;
    // 包围球半径的量化步长及最小值，单位为米。
    static constexpr double kCascadeRadiusQuantizationStep = 0.01;
    // 固定深度偏移的参考长度，单位为米。
    static constexpr float kShadowBiasReferenceLength = 0.01f;
    // 5×5 PCF 的半径为 2 纹素，双线性帐篷滤波额外覆盖 1 纹素。
    static constexpr double kMaxPcfFootprintRadiusTexels = 3.0;

    std::vector<SceneViewGroup> DirectionalLightProxy::getShadowSceneViewGroups(
        std::span<const CameraProxy* const> cameraProxies,
        ViewDataManager& viewDataManager
    )
    {
        std::vector<SceneViewGroup> sceneViewGroups;
        clearCachedViewIds(viewDataManager);
        if (!isCastShadows())
        {
            mCameraShadowCaches.clear();
            return sceneViewGroups;
        }

        // 场景包围盒角点由所有相机和级联共用。
        Boxd sceneBounds = getSceneProxy().getSceneBounds();
        bool hasSceneBounds = sceneBounds.getMin().x <= sceneBounds.getMax().x &&
            sceneBounds.getMin().y <= sceneBounds.getMax().y &&
            sceneBounds.getMin().z <= sceneBounds.getMax().z;
        std::array<double3, 8> sceneCorners;
        if (hasSceneBounds)
            sceneBounds.getVertices(sceneCorners);

        sceneViewGroups.reserve(cameraProxies.size() * mCascadeCount);
        for (const CameraProxy* cameraProxy : cameraProxies)
        {
            float zNear = cameraProxy->getNearPlane();
            float cameraFarPlane = cameraProxy->getFarPlane();
            float zFar = std::min(cameraFarPlane == 0.0f ? FLT_MAX : cameraFarPlane, mShadowDistance);
            // 没有有效的阴影距离区间时，不为此相机生成级联。
            if (!std::isfinite(zNear) || !std::isfinite(cameraFarPlane) ||
                !std::isfinite(mShadowDistance) || zFar <= zNear)
                continue;

            std::vector<SceneView> sceneViews;
            sceneViews.reserve(mCascadeCount);

            uint32_t key = cameraProxy->getIndex();
            auto& cache = mCameraShadowCaches[key];
            cache.viewIds.resize(mCascadeCount);
            cache.cascades.resize(mCascadeCount);
            if (cache.shadowDepthName.empty())
            {
                std::string prefix = "DirectionalLight" + std::to_string(getIndex()) + ".Camera" + std::to_string(cameraProxy->getIndex());
                cache.shadowDepthName = HString(prefix + ".ShadowDepth");
                cache.shadowMaskName = HString(prefix + ".ShadowMask");
            }
            for (uint32_t i = 0; i < mCascadeCount; ++i)
            {
                cache.viewIds[i] = viewDataManager.acquireViewId();
            }

            auto& projMatrix = cameraProxy->getProjectionMatrix();
            double4x4 invProjectionMatrix = glm::inverse(double4x4(projMatrix));
            double4x4 invViewMatrix = glm::inverse(cameraProxy->getViewMatrix());

            // 按指数权重划分相机近裁剪面到阴影最远距离之间的级联区间。
            float weightSum = 0.0f;
            for (uint32_t i = 0; i < mCascadeCount; ++i)
                weightSum += std::pow(mDistributionExponent, float(i));
            float cascadeDistance = zFar - zNear;
            float cascadeNear = zNear;
            float currentWeight = 0.0f;
            for (uint32_t i = 0; i < mCascadeCount; ++i)
            {
                currentWeight += std::pow(mDistributionExponent, float(i));
                float logicalCascadeFar = zNear + (currentWeight / weightSum) * cascadeDistance;
                bool isLastCascade = (i == mCascadeCount - 1);
                // 非末级向远端扩展，形成相邻级联的过渡重叠区。
                float overlapLength = isLastCascade
                    ? 0.0f
                    : mTransitionFraction * (logicalCascadeFar - cascadeNear);
                float renderCascadeFar = std::min(logicalCascadeFar + overlapLength, zFar);
                // 将区间端点映射到裁剪深度，再反投影得到相机视空间的八个角点。
                float ndcNear = (-cascadeNear * projMatrix[2][2] + projMatrix[3][2]) / (-cascadeNear * projMatrix[2][3] + projMatrix[3][3]);
                float ndcFar = (-renderCascadeFar * projMatrix[2][2] + projMatrix[3][2]) / (-renderCascadeFar * projMatrix[2][3] + projMatrix[3][3]);

                double4 cameraViewSpace[8] = {
                    invProjectionMatrix * double4(-1.f, -1.f, ndcNear, 1.f),
                    invProjectionMatrix * double4(-1.f, -1.f, ndcFar, 1.f),
                    invProjectionMatrix * double4(-1.f,  1.f, ndcNear, 1.f),
                    invProjectionMatrix * double4(-1.f,  1.f, ndcFar, 1.f),
                    invProjectionMatrix * double4(1.f, -1.f, ndcNear, 1.f),
                    invProjectionMatrix * double4(1.f, -1.f, ndcFar, 1.f),
                    invProjectionMatrix * double4(1.f,  1.f, ndcNear, 1.f),
                    invProjectionMatrix * double4(1.f,  1.f, ndcFar, 1.f)
                };
                for (int j = 0; j < 8; ++j)
                    cameraViewSpace[j] *= 1.0 / cameraViewSpace[j].w;

                // 在相机视空间求包围球，避免半径随相机旋转变化。
                // 正交投影取区间中点；透视投影按近远截面对角线求球心深度。
                double centerDepth = 0.5 * (double(cascadeNear) + double(renderCascadeFar));
                bool isPerspectiveProjection = std::abs(projMatrix[2][3]) > 1e-6f;
                if (isPerspectiveProjection)
                {
                    double tanHalfFovX = 1.0 / std::abs(double(projMatrix[0][0]));
                    double tanHalfFovY = 1.0 / std::abs(double(projMatrix[1][1]));
                    double nearDiagonalSq = Math::square(tanHalfFovX * cascadeNear)
                        + Math::square(tanHalfFovY * cascadeNear);
                    double farDiagonalSq = Math::square(tanHalfFovX * renderCascadeFar)
                        + Math::square(tanHalfFovY * renderCascadeFar);
                    double frustumLength = double(renderCascadeFar) - double(cascadeNear);
                    double optimalOffset = (nearDiagonalSq - farDiagonalSq) / (2.0 * frustumLength)
                        + 0.5 * frustumLength;
                    centerDepth = std::clamp(double(renderCascadeFar) - optimalOffset,
                        double(cascadeNear), double(renderCascadeFar));
                }

                double3 centerViewSpace(0.0, 0.0, -centerDepth);
                double boundingSphereRadius = 0.0;
                for (int j = 0; j < 8; ++j)
                {
                    double distance = Math::length(double3(cameraViewSpace[j]) - centerViewSpace);
                    boundingSphereRadius = std::max(boundingSphereRadius, distance);
                }
                // 半径按量化步长向上取整，最小为一个步长。
                boundingSphereRadius = std::max(
                    std::ceil(boundingSphereRadius / kCascadeRadiusQuantizationStep) * kCascadeRadiusQuantizationStep,
                    kCascadeRadiusQuantizationStep
                );

                double4 worldSpace[8];
                for (int j = 0; j < 8; ++j)
                    worldSpace[j] = invViewMatrix * cameraViewSpace[j];
                double3 center = double3(invViewMatrix * double4(centerViewSpace, 1.0));

                // 光源视点位于球心上游一个半径处；额外投影物范围由场景包围盒确定。
                double lightFrustumNearOffset = boundingSphereRadius;
                double casterUpstreamExtent = 0.0;
                if (hasSceneBounds)
                {
                    double minProjection = std::numeric_limits<double>::max();
                    for (const double3& corner : sceneCorners)
                        minProjection = std::min(minProjection, Math::dot(corner - center, double3(mDirection)));
                    casterUpstreamExtent = std::max(-minProjection - lightFrustumNearOffset, 0.0);
                }
                double3 upVector = std::abs(mDirection.z) == 1.0f ? double3(0.0, 1.0, 0.0) : double3(0.0, 0.0, 1.0);

                // 以球半径确定正方形投影范围，预留最大滤波半径和每轴半纹素的对齐偏移。
                // 满足：球半径 + 半纹素 <= 投影半宽 - 滤波半径。
                double guardDiameterTexels = 2.0 * kMaxPcfFootprintRadiusTexels + 1.0;
                double usableResolution = std::max(double(mCascadeResolution) - guardDiameterTexels, 1.0);
                double projectionHalfSize = boundingSphereRadius * double(mCascadeResolution) / usableResolution;
                float halfSize = static_cast<float>(projectionHalfSize);
                double worldUnitsPerTexel = (2.0 * projectionHalfSize) / double(mCascadeResolution);

                // 将球心投影到仅由光照方向确定的右轴和上轴，按纹素间距对齐，减少阴影爬动。
                {
                    double3 lightForward, lightRight, lightUp;
                    computeLightSpaceBasis(mDirection, lightForward, lightRight, lightUp);

                    // 网格以世界原点为基准；四舍五入将每轴偏移限制在半纹素内。
                    double projRight = Math::dot(center, lightRight);
                    double projUp = Math::dot(center, lightUp);
                    double snappedProjRight = std::round(projRight / worldUnitsPerTexel) * worldUnitsPerTexel;
                    double snappedProjUp = std::round(projUp / worldUnitsPerTexel) * worldUnitsPerTexel;

                    center += lightRight * (snappedProjRight - projRight) + lightUp * (snappedProjUp - projUp);
                }

                // 用对齐后的球心和上游视点构建光源视图矩阵。
                double3 eye = center - double3(mDirection) * lightFrustumNearOffset;
                double4x4 lightViewMatrix = glm::lookAt(eye, center, upVector);

                // 接收范围的近远平面取包围球沿光照方向的两端，深度跨度为球直径。
                double receiverCenterDistance = -(
                    lightViewMatrix * double4(center, 1.0)
                ).z;
                float receiverNear = static_cast<float>(std::max(
                    receiverCenterDistance - boundingSphereRadius,
                    0.0
                ));
                float receiverFar = static_cast<float>(
                    receiverCenterDistance + boundingSphereRadius
                );

                // 检查级联角点在扣除滤波边界后仍被投影范围覆盖。
                float pcfSafeHalfSize = halfSize
                    - static_cast<float>(kMaxPcfFootprintRadiusTexels * worldUnitsPerTexel);
                float coverageTolerance = std::max(halfSize, 1.0f) * 1e-5f;
                for (int j = 0; j < 8; ++j)
                {
                    float3 viewSpace = float3(lightViewMatrix * worldSpace[j]);
                    assert(std::abs(viewSpace.x) <= pcfSafeHalfSize + coverageTolerance);
                    assert(std::abs(viewSpace.y) <= pcfSafeHalfSize + coverageTolerance);
                    assert(-viewSpace.z >= receiverNear - coverageTolerance);
                    assert(-viewSpace.z <= receiverFar + coverageTolerance);
                }

                float receiverDepthRange = receiverFar - receiverNear;
                assert(receiverDepthRange > 0.0f);
                // 绘制使用右手正交投影，深度映射到 [0, 1]，范围仅覆盖接收区域。
                float4x4 lightProjMatrix = glm::orthoRH_ZO(
                    -halfSize,
                    halfSize,
                    -halfSize,
                    halfSize,
                    receiverNear,
                    receiverFar
                );

                // CPU 剔除向上游扩展至场景边界，保留可能向接收区域投影的物体。
                // 阴影深度通道启用深度钳制，避免这些物体被 GPU 近裁剪面裁掉。
                double4x4 casterCullingProjMatrix = glm::orthoRH_ZO(
                    -projectionHalfSize,
                    projectionHalfSize,
                    -projectionHalfSize,
                    projectionHalfSize,
                    -casterUpstreamExtent,
                    double(receiverFar)
                );
                CullingFrustum casterCullingFrustum(casterCullingProjMatrix * lightViewMatrix);

                // 双精度合成相机视空间到光源裁剪空间的变换，转为单精度后缓存供阴影采样使用。
                double4x4 mainCameraViewToWorld = glm::inverse(cameraProxy->getViewMatrix());
                double4x4 worldToLightClip = double4x4(lightProjMatrix) * lightViewMatrix;
                cache.cascades[i].viewToLightClip = float4x4(worldToLightClip * mainCameraViewToWorld);
                cache.cascades[i].logicalSplitFar = logicalCascadeFar;
                cache.cascades[i].renderSplitFar = renderCascadeFar;
                if (isLastCascade)
                {
                    cache.cascades[i].fadeStart = logicalCascadeFar
                        - mDistanceFadeoutFraction * (logicalCascadeFar - cascadeNear);
                    cache.cascades[i].fadeEnd = logicalCascadeFar;
                }
                else
                {
                    cache.cascades[i].fadeStart = logicalCascadeFar;
                    cache.cascades[i].fadeEnd = renderCascadeFar;
                }
                cascadeNear = logicalCascadeFar;

                // 偏移分布在固定世界尺度与级联纹素尺度之间插值，并按深度跨度归一化。
                float worldSpaceTexelScale = halfSize / static_cast<float>(mCascadeResolution);
                float baseDepthBias = kShadowDepthBias / receiverDepthRange;
                float cascadeDepthBiasScale = kShadowBiasReferenceLength
                    * (1.0f - mCascadeBiasDistribution)
                    + worldSpaceTexelScale * mCascadeBiasDistribution;
                float depthBias = baseDepthBias * cascadeDepthBiasScale * mDepthBias;
                float slopeDepthBias = depthBias * (kShadowSlopeScaleDepthBias * mSlopeBias);
                cache.cascades[i].depthBias = depthBias;
                cache.cascades[i].slopeDepthBias = slopeDepthBias;

                uint32_t shadowDepthRenderMask = getRenderBackend().getRenderTagRegistry().getRenderMask(BuiltinRenderTags::ShadowDepth);

                sceneViews.emplace_back(
                    cache.viewIds[i],
                    ~0u,
                    shadowDepthRenderMask,
                    lightViewMatrix,
                    lightProjMatrix,
                    float4(
                        float((i % CascadeAtlasColumnCount) * mCascadeResolution),
                        float((i / CascadeAtlasColumnCount) * mCascadeResolution),
                        float(mCascadeResolution),
                        float(mCascadeResolution)
                    ),
                    cache.shadowDepthName,
                    OutputRouting::Direct_Write,
                    mShadowCasterMinScreenRadius,
                    casterCullingFrustum
                );
            }

            sceneViewGroups.emplace_back(
                SceneViewGroup::Type::Cascade_Shadow,
                std::move(sceneViews),
                CascadeShadowViewSource{ this, cameraProxy }
            );
        }

        for (auto it = mCameraShadowCaches.begin(); it != mCameraShadowCaches.end();)
        {
            if (it->second.viewIds[0] == UINT32_MAX)
                it = mCameraShadowCaches.erase(it);
            else
                ++it;
        }

        return sceneViewGroups;
    }

    void DirectionalLightProxy::clearCachedViewIds(ViewDataManager& viewDataManager) noexcept
    {
        for (auto& cache : mCameraShadowCaches)
        {
            for (uint32_t& viewId : cache.second.viewIds)
            {
                if (viewId == UINT32_MAX)
                    continue;
                viewDataManager.releaseViewId(viewId);
                viewId = UINT32_MAX;
            }
        }
    }

    HString DirectionalLightProxy::getShadowDepthName(const CameraProxy* cameraProxy) const noexcept
    {
        uint32_t key = cameraProxy->getIndex();
        auto it = mCameraShadowCaches.find(key);
        if (it != mCameraShadowCaches.end())
            return it->second.shadowDepthName;
        return HString();
    }

    HString DirectionalLightProxy::getShadowMaskName(const CameraProxy* cameraProxy) const noexcept
    {
        uint32_t key = cameraProxy->getIndex();
        auto it = mCameraShadowCaches.find(key);
        if (it != mCameraShadowCaches.end())
            return it->second.shadowMaskName;
        return HString();
    }

    std::span<const CascadeShadowData> DirectionalLightProxy::getCascadeShadowData(const CameraProxy* cameraProxy) const noexcept
    {
        uint32_t key = cameraProxy->getIndex();
        auto it = mCameraShadowCaches.find(key);
        if (it != mCameraShadowCaches.end())
            return it->second.cascades;
        return {};
    }

    void DirectionalLightProxy::setAffectAtmosphere(bool affectAtmosphere) noexcept
    {
        mAffectAtmosphere = affectAtmosphere;
    }

    void DirectionalLightProxy::setAtmosphereSunLightIndex(uint32_t atmosphereSunLightIndex) noexcept
    {
        mAtmosphereSunLightIndex = atmosphereSunLightIndex;
    }

    void DirectionalLightProxy::computeLightSpaceBasis(float3 direction, double3& outForward, double3& outRight, double3& outUp) noexcept
    {
        double3 upHint = std::abs(direction.z) == 1.0f ? double3(0.0, 1.0, 0.0) : double3(0.0, 0.0, 1.0);
        outForward = glm::normalize(double3(direction));
        outRight = glm::normalize(glm::cross(outForward, upHint));
        outUp = glm::cross(outRight, outForward);
    }

}
