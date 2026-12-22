#pragma once
#include <Renderer/Proxy/Drawable/MeshRenderProxy.h>
#include <Renderer/SplineManager.h>

#include <optional>
#include <span>
#include <vector>

namespace hyp
{
    class SplineMeshRenderProxy : public MeshRenderProxy
    {
    public:
        SplineMeshRenderProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~SplineMeshRenderProxy() noexcept override;

        VertexLayoutType getVertexLayoutType() const noexcept override;

        // getDrawItems() 在没有区间数据时什么都不画, 否则每个 draw item 的 subInstanceCount 就是区间数;
        // intervals 的 x/y 是区间的起点/终点距离, axisMin/axisMax 是网格在前进轴上的范围
        void setSplineMesh(SplineBakedData&& baked, std::vector<float2>&& intervals, uint32_t forwardAxis, float axisMin, float axisMax);

        std::span<const DrawItem> getDrawItems(const SceneView& view) const noexcept override
        {
            return mSplineIntervalBase ? getDrawItemsLOD0() : std::span<const DrawItem>();
        }

    private:
        void releaseSplineResources() noexcept;

    private:
        std::optional<uint32_t> mSplineDataBase;
        uint32_t mSplineDataWordCount = 0;
        std::optional<uint32_t> mSplineIntervalBase;
        uint32_t mSplineIntervalWordCount = 0;
    };

    template <>
    struct TProxyTraits<ProxyType::Spline_Mesh_Render>
    {
        using Proxy = SplineMeshRenderProxy;
    };
}
