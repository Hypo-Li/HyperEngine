#include "SceneBuilder.h"
#include "Job.h"
#include "MaterialBuilder.h"

#include <Core/Asset/AssetManager.h>
#include <Core/Common/ModuleServiceRegistry.h>
#include <Core/Object/Object.h>
#include <Engine/Component/Collider/BoxCollider.h>
#include <Engine/Component/Collider/CapsuleCollider.h>
#include <Engine/Component/Collider/CompoundCollider.h>
#include <Engine/Component/Collider/ConvexHullCollider.h>
#include <Engine/Component/Collider/MeshCollider.h>
#include <Engine/Component/Collider/SphereCollider.h>
#include <Engine/Component/Environment/Atmosphere.h>
#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Light/SkyLight.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Component/Renderer/TextRenderer.h>
#include <Engine/Font/FontUtility.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Transform.h>

#include <fstream>
#include <string_view>
#include <vector>

namespace hyp::tool
{
    namespace
    {
        HString toHString(const std::string& text)
        {
            return text.empty() ? HString() : HString(std::string_view(text));
        }

        bool isAssetOfClass(const std::string& assetPath, Class* expected)
        {
            Asset* asset = getAssetManager().getAsset(assetPath);
            if (!asset)
                return false;
            Class* rootClass = asset->getRootClass();
            return rootClass && rootClass->isDerivedFrom(expected);
        }

        Material* loadMaterial(const std::string& assetPath)
        {
            if (MaterialInstance* instance = loadMaterialInstance(assetPath))
                return instance;
            return loadMaterialTemplate(assetPath);
        }
    }

    bool isStaticMeshAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, StaticMesh::staticClass());
    }

    bool isFontAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, Font::staticClass());
    }

    bool isConvexHullAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, ConvexHull::staticClass());
    }

    bool isCompoundCollisionAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, CompoundCollision::staticClass());
    }

    bool isSceneAsset(const std::string& assetPath)
    {
        return isAssetOfClass(assetPath, Scene::staticClass());
    }

    StaticMesh* loadStaticMesh(const std::string& assetPath)
    {
        if (!isStaticMeshAsset(assetPath))
            return nullptr;
        return getAssetManager().getAsset(assetPath)->getOrLoadRootObject<StaticMesh>();
    }

    Font* loadFont(const std::string& assetPath)
    {
        if (!isFontAsset(assetPath))
            return nullptr;
        return getAssetManager().getAsset(assetPath)->getOrLoadRootObject<Font>();
    }

    Font* buildFont(const FontSpec& spec, std::string& outError)
    {
        IFontUtility* fontUtility = ModuleServiceRegistry::get().getService<IFontUtility>();
        if (!fontUtility)
        {
            outError = "IFontUtility service is not registered";
            return nullptr;
        }

        std::ifstream file(spec.source, std::ios::binary | std::ios::ate);
        if (!file)
        {
            outError = "cannot open font file '" + spec.source.string() + "'";
            return nullptr;
        }
        const std::streamsize size = file.tellg();
        if (size <= 0)
        {
            outError = "font file '" + spec.source.string() + "' is empty";
            return nullptr;
        }
        file.seekg(0, std::ios::beg);
        std::vector<uint8_t> faceData(static_cast<size_t>(size));
        if (!file.read(reinterpret_cast<char*>(faceData.data()), size))
        {
            outError = "failed to read font file '" + spec.source.string() + "'";
            return nullptr;
        }

        if (!fontUtility->inspectFace(faceData, spec.settings.faceIndex))
        {
            outError = "invalid font face or faceIndex " + std::to_string(spec.settings.faceIndex);
            return nullptr;
        }

        std::optional<FontBakeResult> bakeResult = fontUtility->bake(faceData, spec.settings, {});
        if (!bakeResult)
        {
            outError = "font baking failed for '" + spec.source.string() + "'";
            return nullptr;
        }

        Font* font = createObject<Font>(nullptr);
        font->setSourceFace(std::move(faceData));
        font->setBakeSettings(spec.settings);
        font->applyBakeResult(std::move(*bakeResult), spec.settings);
        return font;
    }

    ConvexHull* loadConvexHull(const std::string& assetPath)
    {
        if (!isConvexHullAsset(assetPath))
            return nullptr;
        return getAssetManager().getAsset(assetPath)->getOrLoadRootObject<ConvexHull>();
    }

    CompoundCollision* loadCompoundCollision(const std::string& assetPath)
    {
        if (!isCompoundCollisionAsset(assetPath))
            return nullptr;
        return getAssetManager().getAsset(assetPath)->getOrLoadRootObject<CompoundCollision>();
    }

    ConvexHull* buildConvexHull(const ConvexHullSpec& spec)
    {
        ConvexHull* hull = createObject<ConvexHull>(nullptr);
        hull->setConvexRadius(spec.convexRadius);
        hull->setPoints(spec.points);
        return hull;
    }

    CompoundCollision* buildCompoundCollision(
        const CompoundCollisionSpec& spec,
        const std::unordered_map<std::string, ConvexHull*>& preparedConvexHulls,
        std::string& outError)
    {
        CompoundCollision* compound = createObject<CompoundCollision>(nullptr);

        auto toSubTransform = [](const CompoundSubShapeTransformSpec& t)
        {
            CompoundCollision::SubShapeTransform out;
            out.localPosition = t.localPosition;
            out.localRotation = t.localRotation;
            out.localScale = t.localScale;
            return out;
        };

        std::vector<CompoundCollision::BoxEntry> boxes;
        boxes.reserve(spec.boxes.size());
        for (const auto& b : spec.boxes)
            boxes.push_back({ BoxShapeDesc{ b.halfExtent }, toSubTransform(b.transform) });
        compound->setBoxes(std::move(boxes));

        std::vector<CompoundCollision::SphereEntry> spheres;
        spheres.reserve(spec.spheres.size());
        for (const auto& s : spec.spheres)
            spheres.push_back({ SphereShapeDesc{ s.radius }, toSubTransform(s.transform) });
        compound->setSpheres(std::move(spheres));

        std::vector<CompoundCollision::CapsuleEntry> capsules;
        capsules.reserve(spec.capsules.size());
        for (const auto& c : spec.capsules)
            capsules.push_back({ CapsuleShapeDesc{ c.halfHeight, c.radius }, toSubTransform(c.transform) });
        compound->setCapsules(std::move(capsules));

        std::vector<CompoundCollision::ConvexHullEntry> hulls;
        hulls.reserve(spec.convexHulls.size());
        for (const auto& ch : spec.convexHulls)
        {
            ConvexHull* hull = nullptr;
            if (auto it = preparedConvexHulls.find(ch.convexHull); it != preparedConvexHulls.end())
                hull = it->second;
            else
                hull = loadConvexHull(ch.convexHull);
            if (!hull)
            {
                outError = "cannot load ConvexHull '" + ch.convexHull + "'";
                return nullptr;
            }
            hulls.push_back({ ConvexHullShapeDesc{ hull }, toSubTransform(ch.transform) });
        }
        compound->setConvexHulls(std::move(hulls));

        return compound;
    }

    Scene* buildScene(
        const SceneSpec& spec,
        const std::unordered_map<std::string, StaticMesh*>& preparedMeshes,
        const std::unordered_map<std::string, Font*>& preparedFonts,
        const std::unordered_map<std::string, ConvexHull*>& preparedConvexHulls,
        const std::unordered_map<std::string, CompoundCollision*>& preparedCompoundCollisions,
        std::string& outError)
    {
        Scene* scene = createObject<Scene>(nullptr);
        std::vector<Entity*> entities;
        entities.reserve(spec.entities.size());

        for (const SceneEntitySpec& entitySpec : spec.entities)
        {
            Entity* entity = scene->createEntity(toHString(entitySpec.name));
            entity->setMobility(entitySpec.mobility);
            entity->setVisible(entitySpec.visible);
            entity->getTransform().setLocalTransform(entitySpec.position, entitySpec.rotation, entitySpec.scale);
            entities.push_back(entity);
        }

        for (size_t i = 0; i < spec.entities.size(); ++i)
        {
            const SceneEntitySpec& entitySpec = spec.entities[i];
            if (entitySpec.parent)
            {
                if (*entitySpec.parent >= entities.size())
                {
                    outError = "entity '" + entitySpec.name + "': invalid parent index";
                    return nullptr;
                }
                entities[i]->setParent(entities[*entitySpec.parent], ReparentMode::Keep_Local);
            }

            if (entitySpec.mesh.empty())
                continue;

            StaticMesh* staticMesh = nullptr;
            if (auto it = preparedMeshes.find(entitySpec.mesh); it != preparedMeshes.end())
                staticMesh = it->second;
            else
                staticMesh = loadStaticMesh(entitySpec.mesh);

            if (!staticMesh)
            {
                outError = "entity '" + entitySpec.name + "': cannot load StaticMesh '" + entitySpec.mesh + "'";
                return nullptr;
            }

            StaticMeshRenderer* renderer = entities[i]->addComponent<StaticMeshRenderer>();
            renderer->setMesh(staticMesh);

            if (entitySpec.overrideMaterials.size() > staticMesh->getMaterialCount())
            {
                outError = "entity '" + entitySpec.name + "': overrideMaterials count (" +
                           std::to_string(entitySpec.overrideMaterials.size()) + ") exceeds mesh material slot count (" +
                           std::to_string(staticMesh->getMaterialCount()) + ")";
                return nullptr;
            }

            for (size_t slot = 0; slot < entitySpec.overrideMaterials.size(); ++slot)
            {
                if (!entitySpec.overrideMaterials[slot].has_value())
                    continue;
                const std::string& materialPath = *entitySpec.overrideMaterials[slot];
                Material* material = loadMaterial(materialPath);
                if (!material)
                {
                    outError = "entity '" + entitySpec.name + "': cannot load override material '" + materialPath + "'";
                    return nullptr;
                }
                renderer->setOverrideMaterial(static_cast<uint32_t>(slot), material);
            }

            if (entitySpec.castShadow)
                renderer->setCastShadow(*entitySpec.castShadow);
            if (entitySpec.receiveDecals)
                renderer->setReceiveDecals(*entitySpec.receiveDecals);
        }

        for (size_t i = 0; i < spec.entities.size(); ++i)
        {
            const SceneEntitySpec& entitySpec = spec.entities[i];
            Entity* entity = entities[i];

            if (entitySpec.directionalLight)
            {
                const DirectionalLightSpec& dl = *entitySpec.directionalLight;
                DirectionalLight* light = entity->addComponent<DirectionalLight>();
                light->setIntensity(dl.intensity);
                light->setColor(dl.color);
                light->setUseTemperature(dl.useTemperature);
                light->setTemperature(dl.temperature);
                light->setCastShadows(dl.castShadows);
                light->setAffectAtmosphere(dl.affectAtmosphere);
                light->setAtmosphereSunLightIndex(dl.atmosphereSunLightIndex);
            }

            if (entitySpec.skyLight)
            {
                const SkyLightSpec& sl = *entitySpec.skyLight;
                SkyLight* sky = entity->addComponent<SkyLight>();
                sky->setLightSource(sl.source);
                sky->setRealTimeCapture(sl.realTimeCapture);
                sky->setIntensity(sl.intensity);
                sky->setColor(sl.color);
            }

            if (entitySpec.atmosphere)
            {
                const AtmosphereSpec& atmo = *entitySpec.atmosphere;
                Atmosphere* comp = entity->addComponent<Atmosphere>();
                comp->setTransformMode(atmo.transformMode);
                comp->setParameters(atmo.parameters);
            }

            if (entitySpec.textRenderer)
            {
                const TextRendererSpec& trSpec = *entitySpec.textRenderer;
                Font* font = nullptr;
                if (auto it = preparedFonts.find(trSpec.font); it != preparedFonts.end())
                    font = it->second;
                else
                    font = loadFont(trSpec.font);
                if (!font)
                {
                    outError = "entity '" + entitySpec.name + "': cannot load Font '" + trSpec.font + "'";
                    return nullptr;
                }

                TextRenderer* tr = entity->addComponent<TextRenderer>();
                tr->setFont(font);
                if (!trSpec.material.empty())
                {
                    Material* mat = loadMaterial(trSpec.material);
                    if (!mat)
                    {
                        outError = "entity '" + entitySpec.name + "': cannot load TextRenderer Material '" + trSpec.material + "'";
                        return nullptr;
                    }
                    tr->setMaterial(mat);
                }
                tr->setText(trSpec.text);
                tr->setFontSize(trSpec.fontSize);
                tr->setLineSpacing(trSpec.lineSpacing);
                tr->setLetterSpacing(trSpec.letterSpacing);
                tr->setHorizontalAlignment(trSpec.horizontalAlignment);
                tr->setMaxWidth(trSpec.maxWidth);
                if (trSpec.anchor)
                    tr->setAnchor(*trSpec.anchor);
            }

            for (const ColliderSpec& colSpec : entitySpec.colliders)
            {
                Collider* collider = nullptr;
                switch (colSpec.kind)
                {
                case ColliderKind::Box:
                {
                    BoxCollider* box = entity->addComponent<BoxCollider>();
                    box->setHalfExtent(colSpec.halfExtent);
                    collider = box;
                    break;
                }
                case ColliderKind::Sphere:
                {
                    SphereCollider* sphere = entity->addComponent<SphereCollider>();
                    sphere->setRadius(colSpec.radius);
                    collider = sphere;
                    break;
                }
                case ColliderKind::Capsule:
                {
                    CapsuleCollider* capsule = entity->addComponent<CapsuleCollider>();
                    capsule->setRadius(colSpec.radius);
                    capsule->setHalfHeight(colSpec.halfHeight);
                    collider = capsule;
                    break;
                }
                case ColliderKind::Mesh:
                {
                    StaticMesh* colMesh = nullptr;
                    if (auto it = preparedMeshes.find(colSpec.mesh); it != preparedMeshes.end())
                        colMesh = it->second;
                    else
                        colMesh = loadStaticMesh(colSpec.mesh);
                    if (!colMesh)
                    {
                        outError = "entity '" + entitySpec.name + "': cannot load collider StaticMesh '" + colSpec.mesh + "'";
                        return nullptr;
                    }
                    MeshCollider* meshCol = entity->addComponent<MeshCollider>();
                    meshCol->setMesh(colMesh);
                    collider = meshCol;
                    break;
                }
                case ColliderKind::ConvexHull:
                {
                    ConvexHull* hull = nullptr;
                    if (auto it = preparedConvexHulls.find(colSpec.convexHull); it != preparedConvexHulls.end())
                        hull = it->second;
                    else
                        hull = loadConvexHull(colSpec.convexHull);
                    if (!hull)
                    {
                        outError = "entity '" + entitySpec.name + "': cannot load ConvexHull '" + colSpec.convexHull + "'";
                        return nullptr;
                    }
                    ConvexHullCollider* hullCol = entity->addComponent<ConvexHullCollider>();
                    hullCol->setHull(hull);
                    collider = hullCol;
                    break;
                }
                case ColliderKind::Compound:
                {
                    CompoundCollision* compound = nullptr;
                    if (auto it = preparedCompoundCollisions.find(colSpec.compoundCollision); it != preparedCompoundCollisions.end())
                        compound = it->second;
                    else
                        compound = loadCompoundCollision(colSpec.compoundCollision);
                    if (!compound)
                    {
                        outError = "entity '" + entitySpec.name + "': cannot load CompoundCollision '" + colSpec.compoundCollision + "'";
                        return nullptr;
                    }
                    CompoundCollider* compCol = entity->addComponent<CompoundCollider>();
                    compCol->setCompoundCollision(compound);
                    collider = compCol;
                    break;
                }
                }
                if (collider)
                {
                    collider->setCenter(colSpec.center);
                    collider->setMotionType(colSpec.motionType);
                    collider->setTrigger(colSpec.isTrigger);
                }
            }
        }

        return scene;
    }
}
