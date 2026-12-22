#include "LocalLight.h"

#include <algorithm>

namespace hyp
{
    REGISTER_CLASS(LocalLight)

    void LocalLight::setAttenuationRadius(float attenuationRadius)
    {
        mAttenuationRadius = std::max(attenuationRadius, 0.0f);
        applyAttenuationRadius();
    }

    void LocalLight::setSourceRadius(float sourceRadius)
    {
        mSourceRadius = std::max(sourceRadius, 0.0f);
        applySourceRadius();
    }

    template <> Type* Reflection::createType<LocalLight>()
    {
        auto c = new TClass<LocalLight, Light>("LocalLight");
        c->setDisplayName("Local Light");
        c->addProperty("Attenuation Radius", &LocalLight::mAttenuationRadius)->setCustomSetter(&LocalLight::setAttenuationRadius)->addAttribute(attr::Range{ 0.0f, 1000000.0f, 0.1f });
        c->addProperty("Source Radius", &LocalLight::mSourceRadius)->setCustomSetter(&LocalLight::setSourceRadius)->addAttribute(attr::Range{ 0.0f, 1000000.0f, 0.01f });
        return c;
    }
}
