#pragma once
#include <Renderer/Proxy/Drawable/DrawableProxy.h>

#include <RenderBase/Proxy/ProxyHandle.h>

#include <span>

namespace hyp
{
    class MaterialProxy;

    class DecalRenderProxy : public DrawableProxy
    {
    public:
        struct Desc
        {
            DrawableProxy::Desc drawable;
            MaterialProxy* material = nullptr;
        };

        DecalRenderProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~DecalRenderProxy() noexcept override;

        void setMaterial(MaterialProxy* material) noexcept
        {
            mDrawItem.material = material;
        }

        std::span<const DrawItem> getDrawItems(const SceneView& view) const noexcept override
        {
            return mDrawItem.material ? std::span<const DrawItem>(&mDrawItem, 1) : std::span<const DrawItem>();
        }

    private:
        DrawItem mDrawItem;
    };

    template <>
    struct TProxyTraits<ProxyType::Decal_Render>
    {
        using Proxy = DecalRenderProxy;
    };
}
