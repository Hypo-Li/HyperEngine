#include <Common/Defines.slang>
#ifndef MATERIAL_DOMAIN
#define MATERIAL_DOMAIN MATERIAL_DOMAIN_VOLUME
#endif
#include <Common/Binding.slang>
#include <Common/VertexPositionOffset.slang>
#include <Common/MaterialIO.slang>
#include <Common/SkyLightData.slang>
#include <Common/RadiosityProbeSampling.slang>
#include <Atmosphere/AtmosphereCommon.slang>

struct CloudParameters
{
    float layerBottomAltitudeKm;
    float layerHeightKm;
    float planetRadiusKm;
    float ellipsoidScaleZ;
    float planetOriginHeightKm;
    float tracingStartDistanceFromCameraKm;
    float tracingMaxDistanceFromCameraKm;
    float tracingMaxDistanceFromCloudLayerEntryKm;
    float viewSampleCountScale;
    float shadowViewSampleCountScale;
    float shadowTracingDistanceKm;
    float stopTracingTransmittanceThreshold;
    uint usePerSampleAtmosphericLightTransmittance;
    float skyLightCloudBottomOcclusion;
    uint padding1;
    uint padding2;
};
[[vk::binding(0, 3)]] ConstantBuffer<CloudParameters> Cloud;
[[vk::binding(1, 3)]] DepthTexture2D SceneDepth;
[[vk::binding(2, 3)]] Texture3D<float4> AerialPerspectiveLut;
[[vk::binding(3, 3)]] SamplerState AerialPerspectiveSampler;
[[vk::binding(4, 3)]] ConstantBuffer<AtmosphereParameters> Atmosphere;
[[vk::binding(5, 3)]] Texture2D<float4> TransmittanceLut;
[[vk::binding(6, 3)]] StructuredBuffer<float4> SkyLightData;
[[vk::binding(7, 3)]] Texture2D<float4> BlueNoiseVec2Texture;

struct CloudPushConstants
{
    float3 lightDirection;
    uint hasAtmosphere;
    float3 lightIntensity;
    float padding1;
};
[[vk::push_constant]] CloudPushConstants PC;

[MATERIAL_CONSTANTS]
[MATERIAL_RESOURCES]
[MATERIAL_IMPLEMENTATION]

static const float2 kPositions[3] = { float2(-1, -3), float2(3, 1), float2(-1, 1) };

[shader("vertex")]
float4 VertexMain(uint vertexID : SV_VertexID) : SV_Position
{
    return float4(kPositions[vertexID], 0, 1);
}

float2 cloudSphereIntersection(float3 origin, float3 direction, float radius)
{
    float a = dot(direction, direction);
    float b = dot(origin, direction);
    float c = dot(origin, origin) - radius * radius;
    float discriminant = b * b - a * c;
    if (discriminant < 0.0 || a <= 0.0)
        return float2(-1.0, -1.0);
    float root = sqrt(discriminant);
    return float2((-b - root) / a, (-b + root) / a);
}

MaterialOutput sampleCloud(float3 positionRWS, float3 viewDirection, float3 cameraPlanetKm, float shadowSampleDistance)
{
    float3 positionKm = cameraPlanetKm + positionRWS * 0.001;
    positionKm.z *= Cloud.ellipsoidScaleZ;
    float altitudeKm = length(positionKm) - Cloud.planetRadiusKm;
    MaterialInput mi;
    mi.positionWS = addWorldOffset(uViewData.cameraOrigin, positionRWS);
    mi.positionRWS = float4(positionRWS, mul(positionRWS, uViewData.worldToViewRot).z);
    mi.viewDirWS = viewDirection;
    mi.time = uFrameData.wrappedTime;
    mi.timeWrapCount = uFrameData.timeWrapCount;
    mi.frameIndex = uFrameData.frameIndex;
#if MATERIAL_USAGE == MATERIAL_USAGE_VOLUMETRIC_CLOUD
    mi.cloudAltitudeKm = altitudeKm;
    mi.cloudAltitudeInLayerKm = altitudeKm - Cloud.layerBottomAltitudeKm;
    mi.cloudNormalizedAltitude = saturate(mi.cloudAltitudeInLayerKm / max(Cloud.layerHeightKm, 0.001));
    mi.cloudShadowSampleDistance = shadowSampleDistance;
#endif
    MaterialOutput mo = MaterialOutput();
    evaluateMaterial(mi, mo);
    return mo;
}

float cloudPhase(float cosTheta, float g)
{
    g = clamp(g, -0.999, 0.999);
    float denominator = max(1.0 + g * g - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g * g) / (12.5663706 * denominator * sqrt(denominator));
}

float cloudPlanetVisibility(float3 positionKm, float3 lightDir, float planetRadiusKm)
{
    float height = length(positionKm);
    float radiusRatio = min(planetRadiusKm / max(height, 1e-6), 1.0);
    float horizonCos = -sqrt(max(0.0, 1.0 - radiusRatio * radiusRatio));
    float lightCos = dot(positionKm / max(height, 1e-6), lightDir);
    float angularRadius = sin(kSunAngularRadiusDeg * DEG_TO_RAD);
    return smoothstep(horizonCos - angularRadius, horizonCos + angularRadius, lightCos);
}

float3 cloudAtmosphericLightTransmittance(float3 positionKm, float3 lightDir)
{
    float planetRadius = PC.hasAtmosphere != 0 ? Atmosphere.bottomRadiusKm : Cloud.planetRadiusKm;
    float visibility = cloudPlanetVisibility(positionKm, lightDir, planetRadius);
    if (PC.hasAtmosphere == 0 || visibility <= 0.0)
        return float3(visibility);
    if (!moveToTopAtmosphere(Atmosphere, positionKm, lightDir))
        return float3(visibility);
    float height = length(positionKm);
    float radiusRatio = min(Atmosphere.bottomRadiusKm / max(height, 1e-6), 1.0);
    float horizonCos = -sqrt(max(0.0, 1.0 - radiusRatio * radiusRatio));
    float lightCos = max(dot(positionKm / height, lightDir), horizonCos);
    return visibility * getTransmittance(Atmosphere, TransmittanceLut, AerialPerspectiveSampler, lightCos, height);
}

float3 cloudSampleLightTransmittance(float3 positionRWS, float3 lightDir, float3 cameraPlanetKm)
{
    if (PC.hasAtmosphere == 0)
    {
        float3 positionKm = cameraPlanetKm + positionRWS * 0.001;
        positionKm.z *= Cloud.ellipsoidScaleZ;
        return cloudAtmosphericLightTransmittance(positionKm, normalize(lightDir * float3(1, 1, Cloud.ellipsoidScaleZ)));
    }
    float3 positionKm = getWorldPos(Atmosphere, addWorldOffset(uViewData.cameraOrigin, positionRWS));
    float directionScale;
    float3 scaledLightDir = scaleWorldDir(Atmosphere, lightDir, directionScale);
    return cloudAtmosphericLightTransmittance(positionKm, scaledLightDir);
}

struct FragmentOutput
{
    float4 color : SV_Target0;
    float4 depth : SV_Target1;
    float4 nearColor : SV_Target2;
};

[shader("fragment")]
FragmentOutput FragmentMain(float4 svPosition : SV_Position)
{
    FragmentOutput output;
    output.color = float4(0, 0, 0, 1);
    output.depth = float4(0.0, 60000.0, 60000.0, 60000.0);
    output.nearColor = float4(0, 0, 0, 1);
    uint temporalIndex = uFrameData.frameIndex % 4u;
    float2 pixelOffset = float2(temporalIndex % 2u, temporalIndex / 2u) * 2.0 + 1.0;
    float2 fullPosition = min(floor(svPosition.xy) * 4.0 + pixelOffset, uViewData.resolution.xy - 0.5);
    float2 uv = fullPosition / uViewData.resolution.xy;
    float4 clip = float4(uv.x * 2.0 - 1.0, (1.0 - uv.y) * 2.0 - 1.0, 0.5, 1.0);
    float4 viewPosition = mul(clip, uViewData.clipToViewUnjittered);
    viewPosition /= viewPosition.w;
    float3 ray = normalize(mul(uViewData.worldToViewRot, viewPosition.xyz));
    float3 cameraPlanetKm = float3(uViewData.cameraOrigin.tile) * (WORLD_TILE_SIZE * 0.001)
        + uViewData.cameraOrigin.offset * 0.001 + float3(0, 0, Cloud.planetOriginHeightKm);
    float3 scaledOrigin = cameraPlanetKm * float3(1, 1, Cloud.ellipsoidScaleZ);
    float3 scaledRay = ray * float3(1, 1, Cloud.ellipsoidScaleZ);
    float bottom = Cloud.planetRadiusKm + Cloud.layerBottomAltitudeKm;
    float top = bottom + max(Cloud.layerHeightKm, 0.001);
    float2 outer = cloudSphereIntersection(scaledOrigin, scaledRay, top);
    if (outer.y <= 0.0)
        return output;
    float start = max(outer.x, 0.0);
    float end = outer.y;
    float2 inner = cloudSphereIntersection(scaledOrigin, scaledRay, bottom);
    if (inner.y > 0.0)
    {
        if (length(scaledOrigin) < bottom)
            start = max(start, inner.y);
        else if (inner.x > start)
            end = min(end, inner.x);
    }
    float entry = start;
    start = max(start, Cloud.tracingStartDistanceFromCameraKm);
    end = min(end, min(Cloud.tracingMaxDistanceFromCameraKm, entry + Cloud.tracingMaxDistanceFromCloudLayerEntryKm));
    // Preserve both sides of the half-resolution footprint at depth edges.
    uint2 footprint = uint2(floor(fullPosition * 0.5)) * 2u;
    float closestDepth = 60000.0;
    float furthestDepth = 0.0;
    for (uint y = 0; y < 2; ++y)
    {
        for (uint x = 0; x < 2; ++x)
        {
            uint2 pixel = min(footprint + uint2(x, y), uint2(uViewData.resolution.xy) - 1u);
            float sceneDepth = SceneDepth[pixel + uint2(uViewData.viewport.xy)].r;
            float distanceKm = 60000.0;
            if (sceneDepth > 0.0)
            {
                float2 sceneUV = (float2(pixel) + 0.5) / uViewData.resolution.xy;
                float4 sceneClip = float4(sceneUV.x * 2.0 - 1.0, 1.0 - sceneUV.y * 2.0, sceneDepth, 1.0);
                float4 scenePosition = mul(sceneClip, uViewData.clipToView);
                distanceKm = min(length(scenePosition.xyz / scenePosition.w) * 0.001, 60000.0);
            }
            closestDepth = min(closestDepth, distanceKm);
            furthestDepth = max(furthestDepth, distanceKm);
        }
    }
    output.depth.yzw = float3(furthestDepth, closestDepth, furthestDepth);
    end = min(end, furthestDepth);
    if (end <= start)
        return output;

    float maxStepCount = clamp(64.0 * Cloud.viewSampleCountScale, 1.0, 256.0);
    // 与 UE 一样按云层内的追踪距离分配样本，15 km 达到最大样本数。
    uint stepCount = uint(max(min(2.0, maxStepCount), maxStepCount * saturate((end - start) / 15.0)));
    float stepKm = (end - start) / float(stepCount);
    // 时间抖动配合云历史重建积累不同的步进样本。
    uint2 noisePixel = uint2(floor(svPosition.xy)) * 4u;
    float sampleOffset = getRadiosityProbeTexelCenter(BlueNoiseVec2Texture, uFrameData.frameIndex % 8u, noisePixel).x;
    float3 transmittance = float3(1);
    float3 luminance = float3(0);
    float3 nearLuminance = float3(0);
    float3 nearTransmittance = float3(1);
    float aerialPerspectiveDistance = 0.0;
    float aerialPerspectiveWeight = 0.0;
    float3 lightDir = normalize(PC.lightDirection);
    float3 atmosphericLightTransmittance = float3(1);
    if (Cloud.usePerSampleAtmosphericLightTransmittance == 0)
    {
        float3 groundPosition = scaledOrigin;
        float3 groundLightDir = normalize(lightDir * float3(1, 1, Cloud.ellipsoidScaleZ));
        float groundRadius = Cloud.planetRadiusKm;
        if (PC.hasAtmosphere != 0)
        {
            groundPosition = getWorldPos(Atmosphere, uViewData.cameraOrigin);
            float directionScale;
            groundLightDir = scaleWorldDir(Atmosphere, lightDir, directionScale);
            groundRadius = Atmosphere.bottomRadiusKm;
        }
        float groundHeight = length(groundPosition);
        float3 groundUp = groundHeight > 1e-6 ? groundPosition / groundHeight : float3(0, 0, 1);
        groundPosition = groundUp * (groundRadius + 0.005);
        atmosphericLightTransmittance = cloudAtmosphericLightTransmittance(groundPosition, groundLightDir);
    }
    float3 skyIrradiance = float3(SkyLightData[0].w + SkyLightData[3].z / 3.0,
        SkyLightData[1].w + SkyLightData[4].z / 3.0,
        SkyLightData[2].w + SkyLightData[5].z / 3.0);
    float3 skyRadiance = max(skyIrradiance, float3(0)) * SkyLightData[kSkyLightRadianceScaleIndex].xyz / PI;
    for (uint i = 0; i < stepCount; ++i)
    {
        float distanceKm = start + (float(i) + sampleOffset) * stepKm;
        float3 relativePosition = ray * (distanceKm * 1000.0);
        MaterialOutput mo = sampleCloud(relativePosition, -ray, cameraPlanetKm, 0.0);
        if (mo.conservativeDensity <= 0.0)
            continue;
        float3 extinction = max(mo.extinction, float3(0));
        if (all(extinction <= 0.0) && all(mo.emissive <= 0.0))
            continue;
        if (any(extinction > 0.0) || any(mo.emissive > 0.0))
        {
            float opacity = 1.0 - exp(-max(extinction.r, max(extinction.g, extinction.b)) * (stepKm * 1000.0));
            float weight = min(transmittance.r, min(transmittance.g, transmittance.b)) * max(opacity, any(mo.emissive > 0.0) ? 1e-4 : 0.0);
            aerialPerspectiveDistance += distanceKm * weight;
            aerialPerspectiveWeight += weight;
        }
        float3 albedo = saturate(mo.albedo);
        float3 opticalDepth = float3(0);
        const uint shadowSteps = 8;
        float shadowStepKm = max(Cloud.shadowTracingDistanceKm, 0.0) / float(shadowSteps);
        for (uint j = 0; j < shadowSteps; ++j)
        {
            float shadowSampleDistance = (float(j) + 0.5) * shadowStepKm * 1000.0;
            float3 shadowPosition = relativePosition + lightDir * shadowSampleDistance;
            float3 shadowPlanetKm = cameraPlanetKm + shadowPosition * 0.001;
            shadowPlanetKm.z *= Cloud.ellipsoidScaleZ;
            float altitude = length(shadowPlanetKm) - bottom;
            if (altitude >= 0.0 && altitude <= Cloud.layerHeightKm)
            {
                MaterialOutput shadowMaterial = sampleCloud(shadowPosition, -ray, cameraPlanetKm, shadowSampleDistance);
                if (shadowMaterial.conservativeDensity > 0.0)
                    opticalDepth += max(shadowMaterial.extinction, float3(0)) * (shadowStepKm * 1000.0);
            }
        }
        float phase = cloudPhase(dot(ray, lightDir), 0.2);
        float contribution = 0.5;
        float occlusion = 0.5;
        float eccentricity = 0.5;
        uint octaveCount = 1;
#if MATERIAL_USAGE == MATERIAL_USAGE_VOLUMETRIC_CLOUD
        phase = lerp(cloudPhase(dot(ray, lightDir), mo.phaseG), cloudPhase(dot(ray, lightDir), mo.phaseG2), saturate(mo.phaseBlend));
        contribution = saturate(mo.multiScatteringContribution);
        occlusion = saturate(mo.multiScatteringOcclusion);
        eccentricity = saturate(mo.multiScatteringEccentricity);
        octaveCount = min(mo.multiScatteringOctaveCount, 2u);
#endif
        float3 lightTransmittance = atmosphericLightTransmittance;
        if (Cloud.usePerSampleAtmosphericLightTransmittance != 0)
            lightTransmittance = cloudSampleLightTransmittance(relativePosition, lightDir, cameraPlanetKm);
        float3 direct = PC.lightIntensity * lightTransmittance * exp(-opticalDepth) * phase;
        float3 emission = max(mo.emissive, float3(0));
        float3 samplePlanetKm = cameraPlanetKm + relativePosition * 0.001;
        samplePlanetKm.z *= Cloud.ellipsoidScaleZ;
        float normalizedAltitude = saturate((length(samplePlanetKm) - bottom) / max(Cloud.layerHeightKm, 0.001));
        float skyVisibility = saturate(1.0 - Cloud.skyLightCloudBottomOcclusion + normalizedAltitude) * saturate(mo.occlusion);
        float3 source = (direct + skyRadiance * skyVisibility) * albedo * extinction + emission;
        float3 stepTransmittance = exp(-extinction * (stepKm * 1000.0));
        float3 integral = source * (1.0 - stepTransmittance) / max(extinction, float3(1e-6));
        integral = select(extinction < float3(1e-6), source * (stepKm * 1000.0), integral);
        float scatteringScale = 1.0;
        float extinctionScale = 1.0;
        float phaseScale = eccentricity;
        float scatteringFactor = contribution;
        float extinctionFactor = occlusion;
        for (uint octave = 0; octave < octaveCount; ++octave)
        {
            scatteringScale *= scatteringFactor;
            extinctionScale *= extinctionFactor;
            float3 multiExtinction = extinction * extinctionScale;
            float3 multiLight = PC.lightIntensity * lightTransmittance * exp(-opticalDepth * extinctionScale) * lerp(0.07957747, phase, phaseScale);
            float3 multiSource = multiLight * albedo * extinction * scatteringScale + emission;
            float3 multiTransmittance = exp(-multiExtinction * (stepKm * 1000.0));
            float3 multiIntegral = multiSource * (1.0 - multiTransmittance) / max(multiExtinction, float3(1e-6));
            integral += select(multiExtinction < float3(1e-6), multiSource * (stepKm * 1000.0), multiIntegral);
            scatteringFactor *= scatteringFactor;
            extinctionFactor *= extinctionFactor;
            phaseScale *= phaseScale;
        }
        float3 luminanceContribution = transmittance * integral;
        luminance += luminanceContribution;
        if (distanceKm <= closestDepth)
        {
            nearLuminance += luminanceContribution;
            nearTransmittance *= stepTransmittance;
        }
        transmittance *= stepTransmittance;
        if (all(transmittance < Cloud.stopTracingTransmittanceThreshold))
            break;
    }
    float meanTransmittance = dot(transmittance, float3(0.3333333));
    if (aerialPerspectiveWeight > 0.0)
        output.depth.x = aerialPerspectiveDistance / aerialPerspectiveWeight;
    if (PC.hasAtmosphere != 0 && aerialPerspectiveWeight > 0.0)
    {
        // LUT 的 alpha 存的是不透明度，RGB 是未乘光源强度的大气散射。
        float distanceKm = aerialPerspectiveDistance / aerialPerspectiveWeight;
        float slice = aerialPerspectiveDepthToSlice(distanceKm);
        float weight = 1.0;
        if (slice < 0.5)
        {
            weight = saturate(slice * 2.0);
            slice = 0.5;
        }
        float w = sqrt(slice / SLICE_COUNT);
        float4 aerialPerspective = weight * AerialPerspectiveLut.SampleLevel(AerialPerspectiveSampler, float3(uv, w), 0.0);
        luminance = luminance * (1.0 - aerialPerspective.a)
            + aerialPerspective.rgb * Atmosphere.sun0Intensity * (1.0 - meanTransmittance);
        float nearMeanTransmittance = dot(nearTransmittance, float3(0.3333333));
        nearLuminance = nearLuminance * (1.0 - aerialPerspective.a)
            + aerialPerspective.rgb * Atmosphere.sun0Intensity * (1.0 - nearMeanTransmittance);
    }
    output.color = float4(luminance * getPreExposure(uViewData), meanTransmittance);
    output.nearColor = float4(nearLuminance * getPreExposure(uViewData), dot(nearTransmittance, float3(0.3333333)));
    return output;
}
