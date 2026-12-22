#pragma once
#include <Core/Common/Api.h>
#include <Renderer/Proxy/InstanceProxy.h>
#include <Renderer/RenderData.h>

#include <Core/Common/Guid.h>
#include <Core/Math/BoxSphereBounds.h>

#include <cstdint>
#include <span>

namespace hyp
{
    class SceneView;

    class HYP_API DrawableProxy : public InstanceProxy
    {
    public:
        struct Desc
        {
            InstanceProxy::Desc instance;
            BoxSphereBoundsd bounds;
            uint32_t renderMask = ~0u;
            int8_t sortOrder = 0;
            // 创建这个代理的 Component 的 Guid, 命中查询靠它找回逻辑层的对象
            Guid owner;
        };

        DrawableProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~DrawableProxy() noexcept override;

        void setLayerMask(uint32_t layerMask) noexcept
        {
            mLayerMask = layerMask;
        }

        uint32_t getLayerMask() const noexcept
        {
            return mLayerMask;
        }

        virtual void setRenderMask(uint32_t renderMask) noexcept
        {
            mRenderMask = renderMask;
        }

        uint32_t getRenderMask() const noexcept
        {
            return mRenderMask;
        }

        void setSortOrder(int8_t sortOrder) noexcept
        {
            mSortOrder = sortOrder;
        }

        int8_t getSortOrder() const noexcept
        {
            return mSortOrder;
        }

        const Guid& getOwner() const noexcept
        {
            return mOwner;
        }

        virtual void setBounds(BoxSphereBoundsd bounds) noexcept;

        // 把 InstanceProxy::setVisible 藏起来, 让子类能在可见性变化时做额外的事
        virtual void setVisible(bool visible) noexcept;

        // 把 InstanceProxy::setMobility 藏起来, 让子类能在 mobility 变化时做额外的事
        virtual void setMobility(Mobility mobility) noexcept;

        Boxd getBoundingBox() const noexcept
        {
            return mBounds.getBox();
        }

        Sphered getBoundingSphere() const noexcept
        {
            return mBounds.getSphere();
        }

        virtual std::span<const DrawItem> getDrawItems(const SceneView& view) const noexcept = 0;

    private:
        uint32_t mLayerMask = ~0u;
        uint32_t mRenderMask = ~0u;
        int8_t mSortOrder = 0;
        Guid mOwner;
        BoxSphereBoundsd mBounds;
    };
}
