#pragma once
#include <Core/Common/Api.h>
#include "Atmosphere.h"
#include "../../Material/Material.h"

namespace hyp
{
    struct VolumetricCloudParameters
    {
        float layerBottomAltitudeKm = 5.0f;
        float layerHeightKm = 10.0f;

        // 没有生效的大气时使用的行星参数。
        float planetRadiusKm = 6360.0f;
        float flattening = 0.0f;

        float tracingStartDistanceFromCameraKm = 0.0f;
        float tracingMaxDistanceFromCameraKm = 350.0f;
        float tracingMaxDistanceFromCloudLayerEntryKm = 50.0f;
        float viewSampleCountScale = 1.0f;
        float shadowViewSampleCountScale = 1.0f;
        float shadowTracingDistanceKm = 15.0f;
        float stopTracingTransmittanceThreshold = 0.005f;
        bool usePerSampleAtmosphericLightTransmittance = false;
        float skyLightCloudBottomOcclusion = 0.5f;

        friend bool operator==(const VolumetricCloudParameters&, const VolumetricCloudParameters&) = default;
    };

    template <> HYP_API Type* Reflection::createType<VolumetricCloudParameters>();

    class VolumetricCloud : public Component
    {
        REFLECT_CLASS(VolumetricCloud)
    public:
        void onRegister() override;

        void onUnregister() override;

        void onVisibilityChanged(bool visible) override;

        void setMaterial(Material* material);

        Material* getMaterial() const noexcept
        {
            return mMaterial;
        }

        void setParameters(const VolumetricCloudParameters& parameters);

        SkyTransformMode getTransformMode() const noexcept { return mTransformMode; }

        void setTransformMode(SkyTransformMode transformMode);

        void updateParameters();

        VolumetricCloudParameters& getParameters() noexcept
        {
            return mParameters;
        }

        const VolumetricCloudParameters& getParameters() const noexcept
        {
            return mParameters;
        }

    private:
        Material* mMaterial = nullptr;
        VolumetricCloudParameters mParameters;
        SkyTransformMode mTransformMode = SkyTransformMode::Origin_At_Planet_Top;
        VolumetricCloudProxyHandle mProxyHandle;
    };

    template <> HYP_API Type* Reflection::createType<VolumetricCloud>();
}
