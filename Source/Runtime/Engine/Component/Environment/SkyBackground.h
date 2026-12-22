#pragma once
#include <Core/Common/Api.h>
#include "../../Framework/Component.h"
#include "../../Material/Material.h"

#include <RenderBase/Proxy/ProxyHandle.h>

namespace hyp
{
    class HYP_API SkyBackground : public Component
    {
        REFLECT_CLASS(SkyBackground)
    public:
        SkyBackground();

        ~SkyBackground() noexcept;

        void onRegister() override;

        void onUnregister() override;

        void onVisibilityChanged(bool visible) override;

        void setMaterial(Material* material);

        Material* getMaterial() const noexcept
        {
            return mMaterial;
        }

        void setIntensity(float intensity);

        float getIntensity() const noexcept
        {
            return mIntensity;
        }

    private:
        Material* mMaterial = nullptr;
        float mIntensity = 1.0f;

        SkyBackgroundProxyHandle mProxyHandle;
    };

    template <> HYP_API Type* Reflection::createType<SkyBackground>();
}
