#include "DirectionalLight.h"
#include "../../Framework/Scene.h"
#include "../../Context.h"

#include <RenderBase/RenderFrontend.h>
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/Proxy/Light/DirectionalLightProxy.h>

#include <limits>

namespace hyp
{
    REGISTER_CLASS(DirectionalLight)

    DirectionalLight::DirectionalLight()
    {
        setIntensity(6.0f);
    }

    void DirectionalLight::onRegister()
    {
        Scene* scene = getScene();
        SceneProxyHandle sceneProxyHandle = scene->getOrCreateSceneProxy();

        Transform& transform = getEntity()->getTransform();
        auto& renderFrontend = Context::get().getRenderFrontend();
        mProxyHandle = renderFrontend.allocateProxyHandle<ProxyType::Directional_Light>();
        renderFrontend.enqueueLambda(
            [sceneProxyHandle,
            proxyHandle = mProxyHandle,
            worldMatrix = transform.getWorldMatrix(),
            direction = -transform.getWorldUpVector(),
            intensity = calculateIntensity(),
            castShadows = isCastShadows(),
            visible = getEntity()->isEffectivelyVisible(),
            cascadeCount = mCascadeCount,
            cascadeResolution = mCascadeResolution,
            shadowDistance = mShadowDistance,
            distributionExponent = mDistributionExponent,
            depthBias = mDepthBias,
            slopeBias = mSlopeBias,
            cascadeBiasDistribution = mCascadeBiasDistribution,
            affectAtmosphere = mAffectAtmosphere,
            atmosphereSunLightIndex = mAtmosphereSunLightIndex,
            transitionFraction = mTransitionFraction,
            distanceFadeoutFraction = mDistanceFadeoutFraction,
            shadowFilterQuality = mShadowFilterQuality,
            shadowCasterMinScreenRadius = mShadowCasterMinScreenRadius
            ](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);

                proxyManager.createProxy(proxyHandle, *sceneProxy, DirectionalLightProxy::Desc{
                    .light = {
                        .instance = { .visible = visible, .worldMatrix = worldMatrix },
                        .intensity = intensity,
                        .castShadows = castShadows
                    },
                    .direction = direction,
                    .cascadeCount = cascadeCount,
                    .cascadeResolution = cascadeResolution,
                    .shadowDistance = shadowDistance,
                    .distributionExponent = distributionExponent,
                    .depthBias = depthBias,
                    .slopeBias = slopeBias,
                    .cascadeBiasDistribution = cascadeBiasDistribution,
                    .affectAtmosphere = affectAtmosphere,
                    .atmosphereSunLightIndex = atmosphereSunLightIndex,
                    .transitionFraction = transitionFraction,
                    .distanceFadeoutFraction = distanceFadeoutFraction,
                    .shadowFilterQuality = shadowFilterQuality,
                    .shadowCasterMinScreenRadius = shadowCasterMinScreenRadius
                });
            }
        );

        scene->registerTransformListener(&transform, this);
    }

    void DirectionalLight::onUnregister()
    {
        Scene* scene = getScene();
        scene->unregisterTransformListener(&getEntity()->getTransform(), this);

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                auto& rendererContext = Context::get().getRendererContext();
                directionalLightProxy->clearCachedViewIds(rendererContext.getViewDataManager());

                proxyManager.destroyProxy(proxyHandle);
            }
        );

        renderFrontend.freeProxyHandle(mProxyHandle);
    }

    void DirectionalLight::onTick(float deltaTime)
    {
    }

    void DirectionalLight::onTransformUpdate(const Transform& transform)
    {
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            worldMatrix = transform.getWorldMatrix(),
            direction = -transform.getWorldUpVector()](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setDirection(direction);
                directionalLightProxy->updateInstanceTransform(worldMatrix);
            }
        );
    }

    void DirectionalLight::applyLightIntensity()
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            intensity = calculateIntensity()](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setIntensity(intensity);
            }
        );
    }

    void DirectionalLight::applyCastShadows()
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            castShadows = isCastShadows()](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setCastShadows(castShadows);
            }
        );
    }

    void DirectionalLight::onVisibilityChanged(bool visible)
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

    void DirectionalLight::setShadowParameters(
        uint32_t cascadeCount,
        uint32_t cascadeResolution,
        float shadowDistance,
        float distributionExponent,
        float depthBias,
        float slopeBias,
        float cascadeBiasDistribution
    )
    {
        mCascadeCount = std::clamp(cascadeCount, 1u, DirectionalLightProxy::MaxCascadeCount);
        mCascadeResolution = cascadeResolution;
        mShadowDistance = shadowDistance;
        mDistributionExponent = std::max(distributionExponent, 0.1f);
        mDepthBias = depthBias;
        mSlopeBias = slopeBias;
        mCascadeBiasDistribution = std::clamp(cascadeBiasDistribution, 0.0f, 1.0f);

        if (!mProxyHandle.isValid())
            return;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            cascadeCount = mCascadeCount, cascadeResolution, shadowDistance,
            distributionExponent = mDistributionExponent, depthBias, slopeBias,
            cascadeBiasDistribution = mCascadeBiasDistribution
            ](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setShadowParameters(
                    cascadeCount,
                    cascadeResolution,
                    shadowDistance,
                    distributionExponent,
                    depthBias,
                    slopeBias,
                    cascadeBiasDistribution
                );
            }
        );
    }

    void DirectionalLight::setTransitionFraction(float transitionFraction)
    {
        mTransitionFraction = transitionFraction;
        if (!mProxyHandle.isValid())
            return;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            transitionFraction](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setTransitionFraction(transitionFraction);
            }
        );
    }

    void DirectionalLight::setDistanceFadeoutFraction(float distanceFadeoutFraction)
    {
        mDistanceFadeoutFraction = distanceFadeoutFraction;
        if (!mProxyHandle.isValid())
            return;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            distanceFadeoutFraction](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setDistanceFadeoutFraction(distanceFadeoutFraction);
            }
        );
    }

    void DirectionalLight::setShadowFilterQuality(ShadowFilterQuality shadowFilterQuality)
    {
        mShadowFilterQuality = shadowFilterQuality;
        if (!mProxyHandle.isValid())
            return;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            shadowFilterQuality](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setShadowFilterQuality(shadowFilterQuality);
            }
        );
    }

    void DirectionalLight::setShadowCasterMinScreenRadius(float shadowCasterMinScreenRadius)
    {
        mShadowCasterMinScreenRadius = shadowCasterMinScreenRadius;
        if (!mProxyHandle.isValid())
            return;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            shadowCasterMinScreenRadius](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setShadowCasterMinScreenRadius(shadowCasterMinScreenRadius);
            }
        );
    }

    void DirectionalLight::setAffectAtmosphere(bool affectAtmosphere)
    {
        mAffectAtmosphere = affectAtmosphere;
        if (!mProxyHandle.isValid())
            return;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            affectAtmosphere](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setAffectAtmosphere(affectAtmosphere);
            }
        );
    }

    void DirectionalLight::setAtmosphereSunLightIndex(uint32_t atmosphereSunLightIndex)
    {
        atmosphereSunLightIndex = std::min(atmosphereSunLightIndex, 1u);
        mAtmosphereSunLightIndex = atmosphereSunLightIndex;
        if (!mProxyHandle.isValid())
            return;
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            atmosphereSunLightIndex](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                DirectionalLightProxy* directionalLightProxy = proxyManager.getProxy(proxyHandle);
                directionalLightProxy->setAtmosphereSunLightIndex(atmosphereSunLightIndex);
            }
        );
    }

    namespace
    {
        struct ShadowParameters
        {
            uint32_t cascadeCount;
            uint32_t cascadeResolution;
            float shadowDistance;
            float distributionExponent;
            float depthBias;
            float slopeBias;
            float cascadeBiasDistribution;
        };

        template <typename T>
        auto makeShadowParameterSetter(T ShadowParameters::* field)
        {
            return [field](DirectionalLight& light, const T& value)
            {
                ShadowParameters parameters{
                    light.getCascadeCount(),
                    light.getCascadeResolution(),
                    light.getShadowDistance(),
                    light.getDistributionExponent(),
                    light.getDepthBias(),
                    light.getSlopeBias(),
                    light.getCascadeBiasDistribution()
                };
                parameters.*field = value;
                light.setShadowParameters(
                    parameters.cascadeCount,
                    parameters.cascadeResolution,
                    parameters.shadowDistance,
                    parameters.distributionExponent,
                    parameters.depthBias,
                    parameters.slopeBias,
                    parameters.cascadeBiasDistribution
                );
            };
        }
    }

    template <> Type* Reflection::createType<ShadowFilterQuality>()
    {
        auto e = new TEnumeration<ShadowFilterQuality>("ShadowFilterQuality");
        e->addValue("None", ShadowFilterQuality::None);
        e->addValue("PCF 1x1", ShadowFilterQuality::PCF_1x1);
        e->addValue("PCF 3x3", ShadowFilterQuality::PCF_3x3);
        e->addValue("PCF 5x5", ShadowFilterQuality::PCF_5x5);
        return e;
    }

    template <> Type* Reflection::createType<DirectionalLight>()
    {
        constexpr float kUnbounded = std::numeric_limits<float>::max();

        auto c = new TClass<DirectionalLight, Light>("DirectionalLight");
        c->setDisplayName("Directional Light");
        c->addProperty("Shadow Caster Min Screen Radius", &DirectionalLight::mShadowCasterMinScreenRadius)
            ->setCustomSetter(&DirectionalLight::setShadowCasterMinScreenRadius)
            ->addAttribute(attr::Range{ 0.0f, 1.0f, 0.001f })
            ->addAttribute(attr::DisplayPriority{ 1 });
        c->addProperty("Affect Atmosphere", &DirectionalLight::mAffectAtmosphere)->setCustomSetter(&DirectionalLight::setAffectAtmosphere);
        c->addProperty("Atmosphere Sun Light Index", &DirectionalLight::mAtmosphereSunLightIndex)
            ->setCustomSetter(&DirectionalLight::setAtmosphereSunLightIndex)
            ->addAttribute(attr::Range{ 0.0f, 1.0f, 1.0f });
        c->addProperty("Cascade Count", &DirectionalLight::mCascadeCount)
            ->setCustomSetter(makeShadowParameterSetter(&ShadowParameters::cascadeCount))
            ->addAttribute(attr::Range{ 1.0f, static_cast<float>(DirectionalLightProxy::MaxCascadeCount), 1.0f });
        c->addProperty("Cascade Resolution", &DirectionalLight::mCascadeResolution)
            ->setCustomSetter(makeShadowParameterSetter(&ShadowParameters::cascadeResolution));
        c->addProperty("Shadow Distance", &DirectionalLight::mShadowDistance)
            ->setCustomSetter(makeShadowParameterSetter(&ShadowParameters::shadowDistance))
            ->addAttribute(attr::Range{ 0.0f, kUnbounded, 1.0f })
            ->addAttribute(attr::Format("%.1f"));
        c->addProperty("Distribution Exponent", &DirectionalLight::mDistributionExponent)
            ->setCustomSetter(makeShadowParameterSetter(&ShadowParameters::distributionExponent))
            ->addAttribute(attr::Range{ 1.0f, 4.0f, 0.05f })
            ->addAttribute(attr::Format("%.2f"));
        c->addProperty("Depth Bias", &DirectionalLight::mDepthBias)->setCustomSetter(makeShadowParameterSetter(&ShadowParameters::depthBias));
        c->addProperty("Slope Bias", &DirectionalLight::mSlopeBias)->setCustomSetter(makeShadowParameterSetter(&ShadowParameters::slopeBias));
        c->addProperty("Cascade Bias Distribution", &DirectionalLight::mCascadeBiasDistribution)
            ->setCustomSetter(makeShadowParameterSetter(&ShadowParameters::cascadeBiasDistribution))
            ->addAttribute(attr::Range{ 0.0f, 1.0f, 0.01f });
        c->addProperty("Cascade Transition Fraction", &DirectionalLight::mTransitionFraction)
            ->setCustomSetter(&DirectionalLight::setTransitionFraction)
            ->addAttribute(attr::Range{ 0.0f, 0.5f, 0.005f });
        c->addProperty("Distance Fadeout Fraction", &DirectionalLight::mDistanceFadeoutFraction)
            ->setCustomSetter(&DirectionalLight::setDistanceFadeoutFraction)
            ->addAttribute(attr::Range{ 0.0f, 0.5f, 0.005f });
        c->addProperty("Shadow Filter Quality", &DirectionalLight::mShadowFilterQuality)->setCustomSetter(&DirectionalLight::setShadowFilterQuality);
        return c;
    }
}
