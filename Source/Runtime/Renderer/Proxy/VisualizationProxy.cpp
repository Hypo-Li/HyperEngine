#include <Renderer/Proxy/VisualizationProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <Core/Math/Math.h>

#include <algorithm>

namespace hyp
{
    VisualizationProxy::VisualizationProxy(SceneProxy& sceneProxy, const Desc& desc) :
        SceneElementProxy(sceneProxy, desc.visible),
        mEntity(desc.entity)
    {
        sceneProxy.registerElement(this);
        setWorldMatrix(desc.worldMatrix);
    }

    VisualizationProxy::~VisualizationProxy() noexcept
    {
        getSceneProxy().unregisterElement(this);
    }

    void VisualizationProxy::setWorldMatrix(const double4x4& worldMatrix) noexcept
    {
        mWorldMatrix = worldMatrix;
        recomputeWorldBounds();
    }

    void VisualizationProxy::setSlots(std::vector<VisualizationSlot>&& slots)
    {
        if (slots == mSlots)
            return;

        mSlots = std::move(slots);
        recomputeLocalBounds();
        recomputeWorldBounds();
    }

    const VisualizationSlot* VisualizationProxy::getRepresentative(const VisualizationMask& mask) const noexcept
    {
        const VisualizationSlot* representative = nullptr;
        for (const VisualizationSlot& slot : mSlots)
        {
            if (!mask.test(slot.visualizerIndex))
                continue;
            if (!representative || slot.priority > representative->priority)
                representative = &slot;
        }
        return representative;
    }

    void VisualizationProxy::recomputeLocalBounds() noexcept
    {
        double3 minCorner(0.0);
        double3 maxCorner(0.0);
        auto include = [&](const double3& center, double radius)
        {
            minCorner = glm::min(minCorner, center - double3(radius));
            maxCorner = glm::max(maxCorner, center + double3(radius));
        };

        for (const VisualizationSlot& slot : mSlots)
        {
            include(slot.bounds.getCenter(), slot.bounds.getRadius());
            include(slot.icon.position, 0.0);
        }

        mLocalBoundsCenter = (minCorner + maxCorner) * 0.5;
        mLocalBoundsRadius = Math::length(maxCorner - minCorner) * 0.5;
    }

    void VisualizationProxy::recomputeWorldBounds() noexcept
    {
        mWorldBoundsCenter = double3(mWorldMatrix * double4(mLocalBoundsCenter, 1.0));
        double maxScale = std::max({ Math::length(double3(mWorldMatrix[0])), Math::length(double3(mWorldMatrix[1])), Math::length(double3(mWorldMatrix[2])) });
        mWorldBoundsRadius = mLocalBoundsRadius * maxScale;
    }
}
