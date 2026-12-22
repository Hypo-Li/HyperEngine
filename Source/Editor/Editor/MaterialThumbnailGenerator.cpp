#include "MaterialThumbnailGenerator.h"
#include "AssetPreviewWindow.h"
#include "ThumbnailSceneTask.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Component/Renderer/GlobeRenderer.h>
#include <Engine/Component/Renderer/SplineMeshRenderer.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Context.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Material/MaterialInstance.h>
#include <Engine/Material/MaterialTemplate.h>
#include <Engine/Mesh/StaticMesh.h>
#include <Engine/Texture/TextureCube.h>

#include <algorithm>

namespace hyp::ed
{
    bool MaterialThumbnailGenerator::supports(const Class& assetClass) const noexcept
    {
        return assetClass.isDerivedFrom(MaterialTemplate::staticClass()) ||
            assetClass.isDerivedFrom(MaterialInstance::staticClass());
    }

    IThumbnailGenerator::Preparation MaterialThumbnailGenerator::prepare(Asset& asset) const
    {
        auto assetLifetime = std::make_shared<ThumbnailAsset>(asset);
        NoGCGuard guard(GarbageCollector::get());
        Material* material = asset.getOrLoadRootObject<Material>();
        auto* materialTemplate = dynamic_cast<MaterialTemplate*>(material);
        if (auto* instance = dynamic_cast<MaterialInstance*>(material))
            materialTemplate = instance->getTemplate();
        if (!material || !materialTemplate || materialTemplate->getDirtyFlags() != MaterialTemplate::DirtyFlags::None)
            return std::unique_ptr<Task>();
        if (materialTemplate->getMaterialDomain() != MaterialDomain::Surface ||
            materialTemplate->getMaterialUsage() == MaterialUsage::Volumetric_Cloud)
            return Work{};

        auto& manager = Context::get().getAssetManager();
        Asset* environmentAsset = manager.getAsset(PreviewAssets::kSkyEnvironmentMap);
        TextureCube* environment = environmentAsset ? environmentAsset->getOrLoadRootObject<TextureCube>() : nullptr;
        if (!environment)
            return std::unique_ptr<Task>();
        std::vector<Texture*> textures;
        textures.emplace_back(environment);
        if (!collectMaterialTextures(*material, textures))
            return std::unique_ptr<Task>();
        const MaterialUsage usage = materialTemplate->getMaterialUsage();
        StaticMesh* mesh = nullptr;
        if (usage != MaterialUsage::Globe)
        {
            Asset* meshAsset = manager.getAsset(PreviewAssets::kMaterialPreviewMesh);
            mesh = meshAsset ? meshAsset->getOrLoadRootObject<StaticMesh>() : nullptr;
            if (!mesh)
                return std::unique_ptr<Task>();
        }
        auto materialRoot = std::make_shared<GCScopeRoot>(GarbageCollector::get(), material);
        ObjectHandle materialHandle = material->getHandle();
        return std::unique_ptr<Task>(std::make_unique<ThumbnailSceneTask>([materialHandle, materialRoot, environment, mesh, usage]() mutable
        {
            Material* material = materialHandle.clazz ? materialHandle.clazz->resolve<Material>(materialHandle) : nullptr;
            if (!material)
                return std::unique_ptr<ThumbnailSceneRenderer>();
            auto sceneRenderer = std::make_unique<ThumbnailSceneRenderer>(*environment);
            if (usage == MaterialUsage::Globe)
            {
                auto* renderer = sceneRenderer->getScene().createEntity("Globe")->addComponent<GlobeRenderer>();
                renderer->setMaterial(material);
                sceneRenderer->frameBounds(BoxSphereBoundsf(renderer->computeBounds()).getSphere());
            }
            else
            {
                Entity* entity = sceneRenderer->getScene().createEntity("Mesh");
                MeshRenderer* renderer;
                if (usage == MaterialUsage::Spline_Mesh)
                {
                    Spline* spline = entity->addComponent<Spline>();
                    const Boxf& bounds = mesh->getOrUpdateBounds().getBox();
                    spline->addPoint(float3(0.0f, bounds.getMin().y, 0.0f));
                    spline->addPoint(float3(0.0f, bounds.getMax().y, 0.0f));
                    auto* splineRenderer = entity->addComponent<SplineMeshRenderer>();
                    splineRenderer->setMesh(mesh);
                    splineRenderer->setSpline(spline);
                    renderer = splineRenderer;
                }
                else
                {
                    auto* staticRenderer = entity->addComponent<StaticMeshRenderer>();
                    staticRenderer->setMesh(mesh);
                    renderer = staticRenderer;
                }
                for (uint32_t slot = 0; slot < renderer->getOverrideMaterialCount(); ++slot)
                    renderer->setOverrideMaterial(slot, material);
                sceneRenderer->frameBounds(mesh->getOrUpdateBounds().getSphere());
            }
            return sceneRenderer;
        }, std::move(textures), mesh, std::move(assetLifetime)));
    }

    bool MaterialThumbnailGenerator::canGenerate(Asset& asset) const
    {
        return !asset.isDirty();
    }
}
