#include <Renderer/Proxy/Drawable/SplineMeshRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <Core/Common/LogSystem.h>

#include <limits>

namespace hyp
{
    SplineMeshRenderProxy::SplineMeshRenderProxy(SceneProxy& sceneProxy, const Desc& desc) :
        MeshRenderProxy(sceneProxy, desc)
    {
        sceneProxy.registerElement(this);
    }

    SplineMeshRenderProxy::~SplineMeshRenderProxy() noexcept
    {
        releaseSplineResources();
        getSceneProxy().unregisterElement(this);
    }

    VertexLayoutType SplineMeshRenderProxy::getVertexLayoutType() const noexcept
    {
        return VertexLayoutType::Spline_Mesh;
    }

    void SplineMeshRenderProxy::setSplineMesh(SplineBakedData&& baked, std::vector<float2>&& intervals, uint32_t forwardAxis, float axisMin, float axisMax)
    {
        releaseSplineResources();

        if (baked.segments.empty() || intervals.empty())
            return;

        constexpr size_t kMaxIntervalCount = std::numeric_limits<uint32_t>::max() / kSplineIntervalWordCount;
        if (intervals.size() > kMaxIntervalCount)
        {
            LOG_ERROR("Instance {} has {} spline intervals, exceeding the limit {}; only the first {} intervals are drawn", getInstanceIndex(), intervals.size(), kMaxIntervalCount, kMaxIntervalCount);
            intervals.resize(kMaxIntervalCount);
        }

        SceneProxy& sceneProxy = getSceneProxy();
        SplineManager& splineManager = sceneProxy.getOrCreateSplineManager();

        const uint32_t dataWordCount = getSplineBakedWordCount(baked);
        const uint32_t intervalWordCount = static_cast<uint32_t>(intervals.size()) * kSplineIntervalWordCount;
        std::optional<uint32_t> dataBase = splineManager.allocate(dataWordCount);
        std::optional<uint32_t> intervalBase = splineManager.allocate(intervalWordCount);
        if (!dataBase || !intervalBase)
        {
            LOG_WARN("SplineManager capacity exhausted; instance {} does not draw its spline mesh for now", getInstanceIndex());
            if (dataBase)
                splineManager.free(*dataBase, dataWordCount);
            if (intervalBase)
                splineManager.free(*intervalBase, intervalWordCount);
            return;
        }

        splineManager.queueUpload(*dataBase, packSplineBakedData(baked, *dataBase));
        splineManager.queueUpload(*intervalBase, packSplineIntervals(intervals, *dataBase, forwardAxis, axisMin, axisMax));
        mSplineDataBase = dataBase;
        mSplineDataWordCount = dataWordCount;
        mSplineIntervalBase = intervalBase;
        mSplineIntervalWordCount = intervalWordCount;

        sceneProxy.getMeshInstanceData(getMeshInstanceIndex()).splineIntervalBase = *intervalBase;
        sceneProxy.markMeshInstanceDataUpdated(getMeshInstanceIndex());
        setSubInstanceCount(static_cast<uint32_t>(intervals.size()));
    }

    void SplineMeshRenderProxy::releaseSplineResources() noexcept
    {
        SceneProxy& sceneProxy = getSceneProxy();

        setSubInstanceCount(0);
        sceneProxy.getMeshInstanceData(getMeshInstanceIndex()).splineIntervalBase = kInvalidSplineIntervalBase;
        sceneProxy.markMeshInstanceDataUpdated(getMeshInstanceIndex());

        if (SplineManager* splineManager = sceneProxy.getSplineManager())
        {
            if (mSplineDataBase)
                splineManager->free(*mSplineDataBase, mSplineDataWordCount);
            if (mSplineIntervalBase)
                splineManager->free(*mSplineIntervalBase, mSplineIntervalWordCount);
        }
        mSplineDataBase.reset();
        mSplineIntervalBase.reset();
        mSplineDataWordCount = 0;
        mSplineIntervalWordCount = 0;
    }
}
