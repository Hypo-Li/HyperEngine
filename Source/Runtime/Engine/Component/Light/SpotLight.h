#pragma once
#include <Core/Common/Api.h>
#include "LocalLight.h"
#include <RenderBase/Proxy/ProxyHandle.h>

namespace hyp
{
    class HYP_API SpotLight : public LocalLight
    {
        REFLECT_CLASS(SpotLight)
    public:
        SpotLight() = default;

        ~SpotLight() noexcept = default;

        virtual void onRegister() override;

        virtual void onUnregister() override;

        virtual void onTick(float deltaTime) override;

        virtual void onTransformUpdate(const Transform& transform) override;

        void onVisibilityChanged(bool visible) override;

        SpotLightProxyHandle getProxyHandle() const noexcept
        {
            return mProxyHandle;
        }

        void setInnerConeAngle(float innerConeAngle);

        float getInnerConeAngle() const noexcept
        {
            return mInnerConeAngle;
        }

        void setOuterConeAngle(float outerConeAngle);

        float getOuterConeAngle() const noexcept
        {
            return mOuterConeAngle;
        }

    protected:
        void applyLightIntensity() override;

        void applyCastShadows() override;

        void applyAttenuationRadius() override;

        void applySourceRadius() override;

    private:
        void applyConeAngles();

    private:
        SpotLightProxyHandle mProxyHandle;
        float mInnerConeAngle = 0.0f;
        float mOuterConeAngle = 44.0f;
    };

    template <> HYP_API Type* Reflection::createType<SpotLight>();
}
