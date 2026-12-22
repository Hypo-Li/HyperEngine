#pragma once
#include <Renderer/Proxy/Drawable/DrawableProxy.h>

namespace hyp
{
    class GSplatRenderProxy : public DrawableProxy
    {
    public:
        using Desc = DrawableProxy::Desc;

        GSplatRenderProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~GSplatRenderProxy() noexcept override;

        void setGSplatId(uint32_t gsplatId)
        {
            mGSplatId = gsplatId;
        }

        uint32_t getGSplatId() const
        {
            return mGSplatId;
        }

        std::span<const DrawItem> getDrawItems(const SceneView& view) const noexcept override
        {
            return {};
        }

    private:
        uint32_t mGSplatId = UINT32_MAX;
    };

    template <>
    struct TProxyTraits<ProxyType::GSplat_Render>
    {
        using Proxy = GSplatRenderProxy;
    };
}
