#pragma once
#include <Core/Common/Api.h>
#include <Renderer/Proxy/SceneElementProxy.h>
#include <Renderer/Visualization/VisualizationItems.h>

#include <Core/Math/Matrix.h>
#include <Core/Math/Vector.h>

#include <cstddef>
#include <span>
#include <vector>

namespace hyp
{
    class HYP_API VisualizationProxy : public SceneElementProxy
    {
    public:
        struct Desc
        {
            Guid entity;
            bool visible = true;
            double4x4 worldMatrix = double4x4(1.0);
        };

        VisualizationProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~VisualizationProxy() noexcept override;

        void setWorldMatrix(const double4x4& worldMatrix) noexcept;

        void setSlots(std::vector<VisualizationSlot>&& slots);

        const Guid& getEntity() const noexcept
        {
            return mEntity;
        }

        const double4x4& getWorldMatrix() const noexcept
        {
            return mWorldMatrix;
        }

        std::span<const VisualizationSlot> getSlots() const noexcept
        {
            return mSlots;
        }

        // 只在 mask 放行的槽位里选, 同优先级取先出现的; 没有放行的槽位时为空
        const VisualizationSlot* getRepresentative(const VisualizationMask& mask) const noexcept;

        const double3& getWorldBoundsCenter() const noexcept
        {
            return mWorldBoundsCenter;
        }

        double getWorldBoundsRadius() const noexcept
        {
            return mWorldBoundsRadius;
        }

    private:
        void recomputeLocalBounds() noexcept;

        void recomputeWorldBounds() noexcept;

    private:
        Guid mEntity;
        double4x4 mWorldMatrix;
        std::vector<VisualizationSlot> mSlots;
        double3 mLocalBoundsCenter{ 0.0 };
        double mLocalBoundsRadius = 0.0;
        double3 mWorldBoundsCenter{ 0.0 };
        double mWorldBoundsRadius = 0.0;
    };

    template <>
    struct TProxyTraits<ProxyType::Visualization>
    {
        using Proxy = VisualizationProxy;
    };
}
