#pragma once
#include <Core/Common/Api.h>
#include "LocalLight.h"
#include <RenderBase/Proxy/ProxyHandle.h>

namespace hyp
{
    class HYP_API PointLight : public LocalLight
    {
        REFLECT_CLASS(PointLight)
    public:
        PointLight() = default;

        ~PointLight() noexcept = default;

        virtual void onRegister() override;

        virtual void onUnregister() override;

        virtual void onTick(float deltaTime) override;

        virtual void onTransformUpdate(const Transform& transform) override;

        void onVisibilityChanged(bool visible) override;

        PointLightProxyHandle getProxyHandle() const noexcept
        {
            return mProxyHandle;
        }

    protected:
        void applyLightIntensity() override;

        void applyCastShadows() override;

        void applyAttenuationRadius() override;

        void applySourceRadius() override;

    private:
        PointLightProxyHandle mProxyHandle;
    };

    template <> HYP_API Type* Reflection::createType<PointLight>();
}
