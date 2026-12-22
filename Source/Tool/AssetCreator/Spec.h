#pragma once
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>
#include <Engine/Component/Environment/Atmosphere.h>
#include <Engine/Component/Light/SkyLight.h>
#include <Engine/Component/Renderer/TextRenderer.h>
#include <Engine/Font/Font.h>
#include <Engine/Material/MaterialParameter.h>
#include <Engine/Physics/CompoundCollision.h>
#include <Engine/Physics/ConvexHull.h>
#include <Engine/Physics/PhysicsTypes.h>
#include <Engine/Texture/SampleState.h>
#include <Engine/Texture/Texture.h>
#include <RenderBase/MaterialTypes.h>
#include <RenderBase/RenderBaseDefines.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hyp::tool
{
    enum class ExistingPolicy
    {
        Error,
        Skip,
        Replace,
        Update,
    };

    struct TextureSpec
    {
        std::string asset;
        std::filesystem::path source;
        std::optional<bool> srgb;
        std::optional<CompressionPreset> compression;
        bool uncompressedHDR = false;
        bool discardAlpha = false;
        bool flipGreen = false;
        bool generateMips = true;
        std::optional<SampleState> sampler;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    enum class ParameterKind
    {
        Bool,
        Int,
        Float,
        Float2,
        Float3,
        Float4,
        Texture2D,
        Texture3D,
        Font,
    };

    struct ParameterSpec
    {
        std::string name;
        ParameterKind kind = ParameterKind::Float;
        MaterialParameterValue value;
        std::string texture;
        std::optional<SampleState> sampler;
        std::string font;
        std::string group;
    };

    struct PrivateTextureSpec
    {
        std::string name;
        std::string texture;
        std::optional<SampleState> sampler;
    };

    struct MaterialSpec
    {
        std::string asset;
        std::optional<MaterialDomain> domain;
        std::optional<MaterialUsage> usage;
        std::optional<BlendMode> blend;
        std::optional<ShadingModel> shading;
        std::optional<float> alphaCutoff;
        std::optional<bool> ditherOpacityMask;
        std::optional<bool> doubleSided;
        std::optional<bool> tangentSpaceNormal;
        std::optional<bool> anisotropic;
        std::string source;
        std::optional<std::string> vertexPositionOffsetSource;
        std::vector<std::string> groups;
        std::vector<ParameterSpec> parameters;
        std::vector<PrivateTextureSpec> privateTextures;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    struct InstanceSpec
    {
        std::string asset;
        std::string parent;
        // Each entry's value is the override; its group is unused.
        std::vector<ParameterSpec> parameters;
        std::optional<float> alphaCutoff;
        std::optional<bool> doubleSided;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    struct MeshSpec
    {
        std::string asset;
        std::filesystem::path source;
        std::vector<std::string> materials;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    struct FontSpec
    {
        std::string asset;
        std::filesystem::path source;
        FontBakeSettings settings;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    struct TextRendererSpec
    {
        std::string font;
        std::string material;
        std::string text;
        float fontSize = 1.0f;
        float lineSpacing = 1.0f;
        float letterSpacing = 0.0f;
        TextHorizontalAlignment horizontalAlignment = TextHorizontalAlignment::Left;
        float maxWidth = 0.0f;
        std::optional<float2> anchor;
    };
    struct DirectionalLightSpec
    {
        float intensity = 6.0f;
        float3 color{ 1.0f, 1.0f, 1.0f };
        bool useTemperature = false;
        float temperature = 6500.0f;
        bool castShadows = true;
        bool affectAtmosphere = true;
        uint32_t atmosphereSunLightIndex = 0;
    };

    struct SkyLightSpec
    {
        SkyLightSource source = SkyLightSource::Captured_Sky;
        bool realTimeCapture = false;
        float intensity = 1.0f;
        float3 color{ 1.0f, 1.0f, 1.0f };
    };

    struct AtmosphereSpec
    {
        SkyTransformMode transformMode = SkyTransformMode::Origin_At_Planet_Top;
        AtmosphereParameters parameters;
    };

    struct ConvexHullSpec
    {
        std::string asset;
        std::vector<float3> points;
        float convexRadius = 0.05f;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    struct CompoundSubShapeTransformSpec
    {
        float3 localPosition{ 0.0f, 0.0f, 0.0f };
        Quaternion localRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        float3 localScale{ 1.0f, 1.0f, 1.0f };
    };

    struct CompoundBoxSubShapeSpec
    {
        float3 halfExtent{ 0.5f, 0.5f, 0.5f };
        CompoundSubShapeTransformSpec transform;
    };

    struct CompoundSphereSubShapeSpec
    {
        float radius = 0.5f;
        CompoundSubShapeTransformSpec transform;
    };

    struct CompoundCapsuleSubShapeSpec
    {
        float halfHeight = 0.5f;
        float radius = 0.5f;
        CompoundSubShapeTransformSpec transform;
    };

    struct CompoundConvexHullSubShapeSpec
    {
        std::string convexHull;
        CompoundSubShapeTransformSpec transform;
    };

    struct CompoundCollisionSpec
    {
        std::string asset;
        std::vector<CompoundBoxSubShapeSpec> boxes;
        std::vector<CompoundSphereSubShapeSpec> spheres;
        std::vector<CompoundCapsuleSubShapeSpec> capsules;
        std::vector<CompoundConvexHullSubShapeSpec> convexHulls;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    enum class ColliderKind
    {
        Box,
        Sphere,
        Capsule,
        Mesh,
        ConvexHull,
        Compound,
    };

    struct ColliderSpec
    {
        ColliderKind kind = ColliderKind::Box;
        float3 center{ 0.0f, 0.0f, 0.0f };
        float3 halfExtent{ 0.5f, 0.5f, 0.5f };
        float radius = 0.5f;
        float halfHeight = 0.5f;
        std::string mesh;
        std::string convexHull;
        std::string compoundCollision;
        MotionType motionType = MotionType::Static;
        bool isTrigger = false;
    };

    struct SceneEntitySpec
    {
        std::string name;
        std::optional<size_t> parent;
        double3 position{ 0.0, 0.0, 0.0 };
        Quaternion rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        float3 scale{ 1.0f, 1.0f, 1.0f };
        Mobility mobility = Mobility::Static;
        bool visible = true;
        std::string mesh;
        std::vector<std::optional<std::string>> overrideMaterials;
        std::optional<bool> castShadow;
        std::optional<bool> receiveDecals;
        std::optional<DirectionalLightSpec> directionalLight;
        std::optional<SkyLightSpec> skyLight;
        std::optional<AtmosphereSpec> atmosphere;
        std::optional<TextRendererSpec> textRenderer;
        std::vector<ColliderSpec> colliders;
    };

    struct SceneSpec
    {
        std::string asset;
        std::vector<SceneEntitySpec> entities;
        ExistingPolicy onExists = ExistingPolicy::Error;
    };

    struct JobSpec
    {
        std::vector<TextureSpec> textures;
        std::vector<MaterialSpec> materials;
        std::vector<InstanceSpec> instances;
        std::vector<MeshSpec> meshes;
        std::vector<FontSpec> fonts;
        std::vector<ConvexHullSpec> convexHulls;
        std::vector<CompoundCollisionSpec> compoundCollisions;
        std::vector<SceneSpec> scenes;
    };

    // Collects every problem in the file instead of stopping at the first one.
    bool parseJobSpec(const std::filesystem::path& specPath, JobSpec& outJob, std::vector<std::string>& outErrors);
}
