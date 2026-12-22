#include "Atmosphere.h"
#include "../../Framework/Scene.h"
#include "../../Context.h"

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/Proxy/Environment/AtmosphereProxy.h>

#include <algorithm>
#include <limits>

namespace hyp
{
    REGISTER_CLASS(Atmosphere)

    Atmosphere::Atmosphere()
    {
    }

    Atmosphere::~Atmosphere() noexcept
    {
    }

    AtmosphereShaderParameters makeAtmosphereShaderParameters(const AtmosphereParameters& params, SkyTransformMode transformMode)
    {
        AtmosphereShaderParameters result;
        result.rayleighScattering = params.rayleighScattering * params.rayleighScatteringScale;
        result.rayleighScaleHeight = params.rayleighScaleHeight;
        result.mieScattering = params.mieScattering * params.mieScatteringScale;
        result.mieScaleHeight = params.mieScaleHeight;
        result.mieAbsorption = params.mieAbsorption * params.mieAbsorptionScale;
        result.miePhaseG = params.mieAnisotropy;
        result.ozoneAbsorption = params.ozoneAbsorption * params.ozoneAbsorptionScale;
        result.ozoneHeight = params.ozoneHeight;
        result.ozoneThickness = params.ozoneThickness;
        result.multiScatteringFactor = params.multiScatteringFactor;
        result.bottomRadiusKm = params.groundRadiusKm;
        result.topRadiusKm = params.groundRadiusKm + params.atmosphereHeightKm;
        result.groundAlbedo = params.groundAlbedo;
        result.ellipsoidScaleZ = transformMode == SkyTransformMode::Origin_At_Planet_Center
            ? 1.0f / (1.0f - std::clamp(params.flattening, 0.0f, 0.5f))
            : 1.0f;
        result.sun0Intensity = float3(0.0f);
        result.sun0Direction = float3(0.0f, 0.0f, 1.0f);
        result.sun1Intensity = float3(0.0f);
        result.sun1Direction = float3(0.0f, 0.0f, 1.0f);
        result.planetOriginHeightKm = transformMode == SkyTransformMode::Origin_At_Planet_Top
            ? params.groundRadiusKm
            : 0.0f;
        return result;
    }

    void Atmosphere::onRegister()
    {
        Scene* scene = getScene();
        SceneProxyHandle sceneProxyHandle = scene->getOrCreateSceneProxy();

        auto& renderFrontend = Context::get().getRenderFrontend();
        mProxyHandle = renderFrontend.allocateProxyHandle<ProxyType::Atmosphere>();
        renderFrontend.enqueueLambda(
            [sceneProxyHandle,
            proxyHandle = mProxyHandle,
            parameters = makeAtmosphereShaderParameters(mParameters, mTransformMode),
            visible = getEntity()->isEffectivelyVisible()
            ](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                proxyManager.createProxy(proxyHandle, *sceneProxy, AtmosphereProxy::Desc{
                    .visible = visible,
                    .parameters = parameters
                });
            }
        );
    }

    void Atmosphere::onUnregister()
    {
        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(proxyHandle);
            }
        );

        renderFrontend.freeProxyHandle(mProxyHandle);
    }

    void Atmosphere::onTick(float deltaTime)
    {
    }

    void Atmosphere::onVisibilityChanged(bool visible)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, visible](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setVisible(visible);
            }
        );
    }

    void Atmosphere::setParameters(const AtmosphereParameters& parameters)
    {
        mParameters = parameters;
        updateParameters();
    }

    void Atmosphere::setTransformMode(SkyTransformMode transformMode)
    {
        mTransformMode = transformMode;
        updateParameters();
    }

    void Atmosphere::updateParameters()
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            parameters = makeAtmosphereShaderParameters(mParameters, mTransformMode)
            ](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                AtmosphereProxy* proxy = proxyManager.getProxy(proxyHandle);
                proxy->updateParameters(parameters);
            }
        );
    }

    template <> Type* Reflection::createType<AtmosphereParameters>()
    {
        constexpr float kUnbounded = std::numeric_limits<float>::max();

        auto s = new TStructure<AtmosphereParameters>("AtmosphereParameters");
        s->addProperty("Ground Albedo", &AtmosphereParameters::groundAlbedo)->addAttribute(attr::LinearColor{});
        s->addProperty("Ground Radius", &AtmosphereParameters::groundRadiusKm)->addAttribute(attr::Range{ 0.0f, kUnbounded, 10.0f })->addAttribute(attr::Format("%.1f"));
        s->addProperty("Flattening", &AtmosphereParameters::flattening)->addAttribute(attr::Range{ 0.0f, 0.5f, 0.0001f })->addAttribute(attr::Format("%.9f"));
        s->addProperty("Atmosphere Height", &AtmosphereParameters::atmosphereHeightKm)->addAttribute(attr::Range{ 0.0f, kUnbounded, 1.0f })->addAttribute(attr::Format("%.1f"));
        s->addProperty("Multi Scattering Factor", &AtmosphereParameters::multiScatteringFactor)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.01f })->addAttribute(attr::Format("%.3f"));
        s->addProperty("Rayleigh Scattering Scale", &AtmosphereParameters::rayleighScatteringScale)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.0001f })->addAttribute(attr::Format("%.5f"));
        s->addProperty("Rayleigh Scattering", &AtmosphereParameters::rayleighScattering)->addAttribute(attr::LinearColor{});
        s->addProperty("Rayleigh Scale Height", &AtmosphereParameters::rayleighScaleHeight)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.1f })->addAttribute(attr::Format("%.2f"));
        s->addProperty("Mie Scattering Scale", &AtmosphereParameters::mieScatteringScale)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.0001f })->addAttribute(attr::Format("%.5f"));
        s->addProperty("Mie Scattering", &AtmosphereParameters::mieScattering)->addAttribute(attr::LinearColor{});
        s->addProperty("Mie Absorption Scale", &AtmosphereParameters::mieAbsorptionScale)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.00001f })->addAttribute(attr::Format("%.6f"));
        s->addProperty("Mie Absorption", &AtmosphereParameters::mieAbsorption)->addAttribute(attr::LinearColor{});
        s->addProperty("Mie Anisotropy", &AtmosphereParameters::mieAnisotropy)->addAttribute(attr::Range{ -0.999f, 0.999f, 0.01f })->addAttribute(attr::Format("%.3f"));
        s->addProperty("Mie Scale Height", &AtmosphereParameters::mieScaleHeight)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.05f })->addAttribute(attr::Format("%.2f"));
        s->addProperty("Ozone Absorption Scale", &AtmosphereParameters::ozoneAbsorptionScale)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.0001f })->addAttribute(attr::Format("%.5f"));
        s->addProperty("Ozone Absorption", &AtmosphereParameters::ozoneAbsorption)->addAttribute(attr::LinearColor{});
        s->addProperty("Ozone Height", &AtmosphereParameters::ozoneHeight)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.5f })->addAttribute(attr::Format("%.2f"));
        s->addProperty("Ozone Thickness", &AtmosphereParameters::ozoneThickness)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.5f })->addAttribute(attr::Format("%.2f"));
        return s;
    }

    template <> Type* Reflection::createType<SkyTransformMode>()
    {
        auto e = new TEnumeration<SkyTransformMode>("SkyTransformMode");
        e->addValue("Origin At Planet Top", SkyTransformMode::Origin_At_Planet_Top);
        e->addValue("Origin At Planet Center", SkyTransformMode::Origin_At_Planet_Center);
        return e;
    }

    template <> Type* Reflection::createType<Atmosphere>()
    {
        auto c = new TClass<Atmosphere, Component>("Atmosphere");
        c->addProperty("Transform Mode", &Atmosphere::mTransformMode)->setCustomSetter(&Atmosphere::setTransformMode);
        c->addProperty("Parameters", &Atmosphere::mParameters)->setCustomSetter(&Atmosphere::setParameters);
        return c;
    }

}
