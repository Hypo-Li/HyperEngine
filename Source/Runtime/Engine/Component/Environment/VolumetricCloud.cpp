#include "VolumetricCloud.h"
#include "../../Context.h"
#include "../../Framework/Scene.h"

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/Proxy/Environment/VolumetricCloudProxy.h>

#include <algorithm>
#include <limits>

namespace hyp
{
    REGISTER_CLASS(VolumetricCloud)

    namespace
    {
        VolumetricCloudShaderParameters makeVolumetricCloudShaderParameters(const VolumetricCloudParameters& params, SkyTransformMode transformMode)
        {
            VolumetricCloudShaderParameters result;
            result.layerBottomAltitudeKm = params.layerBottomAltitudeKm;
            result.layerHeightKm = params.layerHeightKm;
            result.planetRadiusKm = params.planetRadiusKm;
            result.ellipsoidScaleZ = transformMode == SkyTransformMode::Origin_At_Planet_Center
                ? 1.0f / (1.0f - std::clamp(params.flattening, 0.0f, 0.5f))
                : 1.0f;
            result.planetOriginHeightKm = transformMode == SkyTransformMode::Origin_At_Planet_Top
                ? params.planetRadiusKm
                : 0.0f;
            result.tracingStartDistanceFromCameraKm = params.tracingStartDistanceFromCameraKm;
            result.tracingMaxDistanceFromCameraKm = params.tracingMaxDistanceFromCameraKm;
            result.tracingMaxDistanceFromCloudLayerEntryKm = params.tracingMaxDistanceFromCloudLayerEntryKm;
            result.viewSampleCountScale = params.viewSampleCountScale;
            result.shadowViewSampleCountScale = params.shadowViewSampleCountScale;
            result.shadowTracingDistanceKm = params.shadowTracingDistanceKm;
            result.stopTracingTransmittanceThreshold = params.stopTracingTransmittanceThreshold;
            result.usePerSampleAtmosphericLightTransmittance = params.usePerSampleAtmosphericLightTransmittance ? 1u : 0u;
            result.skyLightCloudBottomOcclusion = std::clamp(params.skyLightCloudBottomOcclusion, 0.0f, 1.0f);
            return result;
        }
    }

    void VolumetricCloud::onRegister()
    {
        MaterialProxyHandle materialHandle;
        if (mMaterial)
            materialHandle = mMaterial->getOrCreateMaterialProxy();

        SceneProxyHandle sceneProxyHandle = getScene()->getOrCreateSceneProxy();
        auto& renderFrontend = Context::get().getRenderFrontend();
        mProxyHandle = renderFrontend.allocateProxyHandle<ProxyType::Volumetric_Cloud>();
        renderFrontend.enqueueLambda(
            [sceneProxyHandle, proxyHandle = mProxyHandle, materialHandle,
            parameters = makeVolumetricCloudShaderParameters(mParameters, mTransformMode),
            visible = getEntity()->isEffectivelyVisible()](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                proxyManager.createProxy(proxyHandle, *sceneProxy, VolumetricCloudProxy::Desc{
                    .visible = visible,
                    .material = materialHandle.isValid() ? proxyManager.getProxy(materialHandle) : nullptr,
                    .parameters = parameters
                });
            }
        );
    }

    void VolumetricCloud::onUnregister()
    {
        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(proxyHandle);
            }
        );
        renderFrontend.freeProxyHandle(mProxyHandle);
        mProxyHandle.reset();
    }

    void VolumetricCloud::onVisibilityChanged(bool visible)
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

    void VolumetricCloud::setMaterial(Material* material)
    {
        if (mMaterial == material)
            return;
        mMaterial = material;

        if (!mProxyHandle.isValid())
            return;

        MaterialProxyHandle materialHandle;
        if (material)
            materialHandle = material->getOrCreateMaterialProxy();

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, materialHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                proxyManager.getProxy(proxyHandle)->setMaterial(
                    materialHandle.isValid() ? proxyManager.getProxy(materialHandle) : nullptr
                );
            }
        );
    }

    void VolumetricCloud::setParameters(const VolumetricCloudParameters& parameters)
    {
        mParameters = parameters;
        updateParameters();
    }

    void VolumetricCloud::setTransformMode(SkyTransformMode transformMode)
    {
        mTransformMode = transformMode;
        updateParameters();
    }

    void VolumetricCloud::updateParameters()
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, parameters = makeVolumetricCloudShaderParameters(mParameters, mTransformMode)](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->updateParameters(parameters);
            }
        );
    }

    template <> Type* Reflection::createType<VolumetricCloudParameters>()
    {
        constexpr float kUnbounded = std::numeric_limits<float>::max();

        auto s = new TStructure<VolumetricCloudParameters>("VolumetricCloudParameters");
        s->addProperty("Layer Bottom Altitude", &VolumetricCloudParameters::layerBottomAltitudeKm)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.1f });
        s->addProperty("Layer Height", &VolumetricCloudParameters::layerHeightKm)->addAttribute(attr::Range{ 0.1f, kUnbounded, 0.1f });
        s->addProperty("Planet Radius", &VolumetricCloudParameters::planetRadiusKm)->addAttribute(attr::Range{ 0.1f, kUnbounded, 10.0f });
        s->addProperty("Flattening", &VolumetricCloudParameters::flattening)->addAttribute(attr::Range{ 0.0f, 0.5f, 0.0001f })->addAttribute(attr::Format("%.9f"));
        s->addProperty("Tracing Start Distance From Camera", &VolumetricCloudParameters::tracingStartDistanceFromCameraKm)->addAttribute(attr::Range{ 0.0f, kUnbounded, 0.1f });
        s->addProperty("Tracing Max Distance From Camera", &VolumetricCloudParameters::tracingMaxDistanceFromCameraKm)->addAttribute(attr::Range{ 0.1f, kUnbounded, 1.0f });
        s->addProperty("Tracing Max Distance From Cloud Layer Entry", &VolumetricCloudParameters::tracingMaxDistanceFromCloudLayerEntryKm)->addAttribute(attr::Range{ 0.1f, kUnbounded, 1.0f });
        s->addProperty("View Sample Count Scale", &VolumetricCloudParameters::viewSampleCountScale)->addAttribute(attr::Range{ 0.05f, kUnbounded, 0.05f });
        s->addProperty("Shadow View Sample Count Scale", &VolumetricCloudParameters::shadowViewSampleCountScale)->addAttribute(attr::Range{ 0.05f, kUnbounded, 0.05f });
        s->addProperty("Shadow Tracing Distance", &VolumetricCloudParameters::shadowTracingDistanceKm)->addAttribute(attr::Range{ 0.01f, kUnbounded, 0.1f });
        s->addProperty("Stop Tracing Transmittance Threshold", &VolumetricCloudParameters::stopTracingTransmittanceThreshold)->addAttribute(attr::Range{ 0.0f, 1.0f, 0.001f });
        s->addProperty("Use Per Sample Atmospheric Light Transmittance", &VolumetricCloudParameters::usePerSampleAtmosphericLightTransmittance);
        s->addProperty("Sky Light Cloud Bottom Occlusion", &VolumetricCloudParameters::skyLightCloudBottomOcclusion)->addAttribute(attr::Range{ 0.0f, 1.0f, 0.01f });
        return s;
    }

    template <> Type* Reflection::createType<VolumetricCloud>()
    {
        auto c = new TClass<VolumetricCloud, Component>("VolumetricCloud");
        c->setDisplayName("Volumetric Cloud");
        c->addProperty("Material", &VolumetricCloud::mMaterial)->addAttribute(attr::AssetPicker{})->setCustomSetter(&VolumetricCloud::setMaterial);
        c->addProperty("Transform Mode", &VolumetricCloud::mTransformMode)->setCustomSetter(&VolumetricCloud::setTransformMode);
        c->addProperty("Parameters", &VolumetricCloud::mParameters)->setCustomSetter(&VolumetricCloud::setParameters);
        return c;
    }
}
