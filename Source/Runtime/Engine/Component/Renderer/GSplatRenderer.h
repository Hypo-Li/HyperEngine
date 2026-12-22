#pragma once
#include <Core/Common/Api.h>
#include "Renderer.h"
#include "../../Framework/Transform.h"
#include "../../GSplat/GSplat.h"

#include <RenderBase/Proxy/ProxyHandle.h>

namespace hyp
{
    class HYP_API GSplatRenderer : public Renderer, public ITransformListener
    {
        REFLECT_CLASS(GSplatRenderer)
    public:
        GSplatRenderer() = default;

        ~GSplatRenderer() noexcept = default;

        void onRegister() override;

        void onUnregister() override;

        void onVisibilityChanged(bool visible) override;

        void onTick(float deltaTime) override;

        void onTransformUpdate(const Transform& transform) override;

        void setGSplat(GSplat* gsplat);

        GSplat* getGSplat() const noexcept
        {
            return mGSplat;
        }

        BoxSphereBoundsd computeBounds() override;

    private:
        GSplat* mGSplat = nullptr;
        GSplatRenderProxyHandle mProxyHandle;
    };

    template <> HYP_API Type* Reflection::createType<GSplatRenderer>();
}
