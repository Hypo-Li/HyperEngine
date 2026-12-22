#pragma once
#include <Common/Defines.slang>
#include "MaterialBuiltins.slang"
#include "WorldCoordinate.slang"

#ifndef MATERIAL_DOMAIN
    #define MATERIAL_DOMAIN MATERIAL_DOMAIN_SURFACE
#endif

enum ShadingModel : uint
{
    Unlit = 0,
    Standard = 1,
    Clear_Coat = 2,
    Sheen = 3,
};

// evaluateMaterial() 的输入/输出类型, 各材质模板(Opaque.slang/ShadowDepth.slang 等)共享同一份
// 定义——RenderTagFlags::GeometryOnly 的模板(比如 ShadowDepth)虽然从不实际调用 evaluateMaterial(),
// 但材质自己的 evaluateMaterial 源码仍然会被无差别 splice 进这些模板编译(为了让共享 shader 和
// 逐材质 shader 的输入完全一致), 所以这两个类型必须在所有模板里都能解析到, 不能只在 Opaque.slang
// 里定义
#if MATERIAL_DOMAIN == MATERIAL_DOMAIN_SKY

// direction 指向光源
struct MainLight
{
    float3 direction;
    float3 intensity;
};

struct MaterialInput
{
    // 指向相机, 和表面域一致, 所以采样 cubemap 时需要取负
    float3 viewDirWS;
    float time;
    MainLight mainLights[2];
};

#elif MATERIAL_DOMAIN == MATERIAL_DOMAIN_VOLUME

struct MaterialInput
{
    WorldCoord positionWS;
    // xyz 相对相机的世界坐标, w 为视空间深度。
    float4 positionRWS;
    // 从采样点指向相机；阴影采样时也不变为光源方向。
    float3 viewDirWS;
    float time;
    uint timeWrapCount;
    uint frameIndex;
#if MATERIAL_USAGE == MATERIAL_USAGE_VOLUMETRIC_CLOUD
    // 与大气一致的缩放空间高度；椭球时不是大地法线高度。
    float cloudAltitudeKm;
    float cloudAltitudeInLayerKm;
    float cloudNormalizedAltitude;
    // 从视线采样点到当前光源方向采样点的距离，单位 m；视线采样时为 0。
    float cloudShadowSampleDistance;
#endif
};

#else

struct MaterialInput
{
    float3 normalWS;
    float4 tangentWS;
    float4 color;
    float2 texCoords[4];
    float3 viewDirWS;
    float time;
    uint frameIndex;
    float4 positionRWS;
    // xy 为当前 Pass 渲染目标的像素坐标, z 为设备深度, 均与 SV_Position 一致
    float3 pixelPosition;
    float2 viewportSize;
    WorldCoord positionWS;
    float3x4 relativeWorldToObject;
    float twoSidedSign;
    uint instanceIndex;
    // Globe usage 下是 GlobeTileRecord 的下标，可传给 sampleGlobeImagery。
    uint subInstanceIndex;
#if MATERIAL_USAGE == MATERIAL_USAGE_SPLINE_MESH
    float splineDistance;
    float splineNormalizedDistance;
#elif MATERIAL_USAGE == MATERIAL_USAGE_GLOBE
    float globeElevation;
    float globeElevationExaggeration;
#endif
};

#endif

#if MATERIAL_USAGE == MATERIAL_USAGE_GLOBE && MATERIAL_DOMAIN == MATERIAL_DOMAIN_SURFACE
float3 sampleGlobeImagery(uint tileIndex, float2 tileUv);
#endif

#if MATERIAL_DOMAIN == MATERIAL_DOMAIN_SKY

struct MaterialOutput
{
    float3 emissive;

    __init()
    {
        emissive = float3(0);
    }
};

#elif MATERIAL_DOMAIN == MATERIAL_DOMAIN_VOLUME

struct MaterialOutput
{
    // 消光系数单位为 1/m；emissive 是单位长度上的自发光亮度贡献。
    float3 extinction;
    float3 albedo;
    float3 emissive;
    float occlusion;
    // 小于等于零表示此处没有消光和自发光；正值不作为实际密度。
    float conservativeDensity;
#if MATERIAL_USAGE == MATERIAL_USAGE_VOLUMETRIC_CLOUD
    float phaseG;
    float phaseG2;
    float phaseBlend;
    float multiScatteringContribution;
    float multiScatteringOcclusion;
    float multiScatteringEccentricity;
    uint multiScatteringOctaveCount;
#endif

    __init()
    {
        extinction = float3(0);
        albedo = float3(1);
        emissive = float3(0);
        occlusion = 1;
        conservativeDensity = 1;
#if MATERIAL_USAGE == MATERIAL_USAGE_VOLUMETRIC_CLOUD
        phaseG = 0.2;
        phaseG2 = 0.0;
        phaseBlend = 0.0;
        multiScatteringContribution = 0.5;
        multiScatteringOcclusion = 0.5;
        multiScatteringEccentricity = 0.5;
        multiScatteringOctaveCount = 1;
#endif
    }
};

#elif MATERIAL_DOMAIN == MATERIAL_DOMAIN_DECAL

struct MaterialOutput
{
    float3 emissive;
    float3 baseColor;
    float metallic;
    float roughness;
    float specular;
    float3 normal;
    float opacity;

    __init()
    {
        emissive = float3(0);
        baseColor = float3(1);
        metallic = 0;
        roughness = 0.5;
        specular = 0.5;
        normal = float3(0, 0, 1);
        opacity = 1;
    }
};

#else

struct MaterialOutput
{
    float3 emissive;
    float3 baseColor;
    float metallic;
    float roughness;
    float specular;
    float3 normal;
    float occlusion;
    float opacity;

    // 正交于 shading model 的开关(Standard/Clear_Coat 都能用), IS_ANISOTROPIC 为 0 时
    // anisotropyTangent 不必赋值
#if IS_ANISOTROPIC
    float anisotropy;
    float3 anisotropyTangent;
#endif

#if SHADING_MODEL == SHADING_MODEL_CLEAR_COAT || SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
    float clearCoat;
    float clearCoatRoughness;
    float3 clearCoatNormal;
#endif

#if SHADING_MODEL == SHADING_MODEL_SHEEN || SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
    float3 sheenColor;
    float sheenRoughness;
#endif

#if SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
    ShadingModel shadingModel;
#endif

    __init()
    {
        emissive = float3(0);
        baseColor = float3(1);
        metallic = 0;
        roughness = 0.5;
        specular = 0.5;
        normal = float3(0, 0, 1);
        occlusion = 1;
        opacity = 1;
#if IS_ANISOTROPIC
        anisotropy = 0;
        anisotropyTangent = float3(1, 0, 0);
#endif
#if SHADING_MODEL == SHADING_MODEL_CLEAR_COAT || SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
        clearCoat = 0;
        clearCoatRoughness = 0;
        clearCoatNormal = float3(0, 0, 1);
#endif
#if SHADING_MODEL == SHADING_MODEL_SHEEN || SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
        sheenColor = float3(0);
        sheenRoughness = 0.5;
#endif
#if SHADING_MODEL == SHADING_MODEL_FROM_MATERIAL
        shadingModel = ShadingModel::Standard;
#endif
    }
};

#endif
