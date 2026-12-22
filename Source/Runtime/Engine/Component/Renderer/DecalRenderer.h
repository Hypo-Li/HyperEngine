#pragma once
#include <Core/Common/Api.h>
#include "Renderer.h"
#include "../../Framework/Transform.h"
#include "../../Material/Material.h"

#include <Core/Math/Box.h>
#include <Core/Math/Vector.h>
#include <RenderBase/Proxy/ProxyHandle.h>

namespace hyp
{
    class HYP_API DecalRenderer : public Renderer, public ITransformListener
    {
        REFLECT_CLASS(DecalRenderer)
    public:
        DecalRenderer() = default;

        ~DecalRenderer() noexcept;

        void onRegister() override;

        void onUnregister() override;

        void onVisibilityChanged(bool visible) override;

        void onTransformUpdate(const Transform& transform) override;

        void onMobilityChanged(Mobility mobility) override;

        void setMaterial(Material* material);

        Material* getMaterial() const noexcept
        {
            return mMaterial;
        }

        // 沿实体局部 (右, 前, 上) 轴的半边长
        void setDecalSize(float3 decalSize);

        float3 getDecalSize() const noexcept
        {
            return mDecalSize;
        }

        void setSortOrder(int8_t sortOrder);

        int8_t getSortOrder() const noexcept
        {
            return mSortOrder;
        }

        BoxSphereBoundsd computeBounds() override;

    private:
        double4x4 computeWorldMatrix() const;

    private:
        Material* mMaterial = nullptr;
        float3 mDecalSize = float3(2.56f, 1.28f, 2.56f);
        int8_t mSortOrder = 0;

        DecalRenderProxyHandle mProxyHandle;
    };

    template <> HYP_API Type* Reflection::createType<DecalRenderer>();
}
