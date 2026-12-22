#pragma once
#include <Renderer/Proxy/SceneElementProxy.h>

#include <RHI/Buffer.h>
#include <RHI/CommandList.h>

namespace hyp
{
    class MaterialProxy;

    struct VolumetricCloudShaderParameters
    {
        float layerBottomAltitudeKm = 5.0f;
        float layerHeightKm = 10.0f;
        // 这些行星参数是没有活动大气时使用的后备值。
        float planetRadiusKm = 6360.0f;
        float ellipsoidScaleZ = 1.0f;
        float planetOriginHeightKm = 6360.0f;
        float tracingStartDistanceFromCameraKm = 0.0f;
        float tracingMaxDistanceFromCameraKm = 350.0f;
        float tracingMaxDistanceFromCloudLayerEntryKm = 50.0f;
        float viewSampleCountScale = 1.0f;
        float shadowViewSampleCountScale = 1.0f;
        float shadowTracingDistanceKm = 15.0f;
        float stopTracingTransmittanceThreshold = 0.005f;
        uint32_t usePerSampleAtmosphericLightTransmittance = 0;
        float skyLightCloudBottomOcclusion = 0.5f;
        uint32_t padding[2] = {};

        friend bool operator==(const VolumetricCloudShaderParameters&, const VolumetricCloudShaderParameters&) = default;
    };

    static_assert(sizeof(VolumetricCloudShaderParameters) == 64);

    class VolumetricCloudProxy : public SceneElementProxy
    {
    public:
        struct Desc
        {
            bool visible = true;
            MaterialProxy* material = nullptr;
            VolumetricCloudShaderParameters parameters;
        };

        VolumetricCloudProxy(SceneProxy& sceneProxy, const Desc& desc);
        ~VolumetricCloudProxy() noexcept override;

        void setMaterial(MaterialProxy* material) noexcept { mMaterial = material; }
        MaterialProxy* getMaterial() const noexcept { return mMaterial; }

        void updateParameters(const VolumetricCloudShaderParameters& parameters);
        const VolumetricCloudShaderParameters& getParameters() const noexcept { return mParameters; }
        void prepare(rhi::CommandList& cmdList);
        rhi::Buffer& getParametersBuffer() const noexcept { return *mParametersBuffer; }

    private:
        void uploadToGPU(rhi::CommandList& cmdList);

        MaterialProxy* mMaterial;
        VolumetricCloudShaderParameters mParameters;
        bool mParametersDirty = true;
        TRefCountPtr<rhi::Buffer> mParametersBuffer;
    };

    template <>
    struct TProxyTraits<ProxyType::Volumetric_Cloud>
    {
        using Proxy = VolumetricCloudProxy;
    };
}
