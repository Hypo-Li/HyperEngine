#include "MeshThumbnailGenerator.h"
#include "ThumbnailSceneTask.h"
#include "AssetPreviewWindow.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Context.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Mesh/SkeletalMesh.h>
#include <Engine/Mesh/StaticMesh.h>
#include <Engine/Texture/TextureCube.h>

#include <algorithm>

namespace hyp::ed
{
    bool MeshThumbnailGenerator::supports(const Class& assetClass) const noexcept
    {
        return assetClass.isDerivedFrom(StaticMesh::staticClass()) ||
            assetClass.isDerivedFrom(SkeletalMesh::staticClass());
    }

    IThumbnailGenerator::Preparation MeshThumbnailGenerator::prepare(Asset& asset) const
    {
        auto assetLifetime = std::make_shared<ThumbnailAsset>(asset);
        NoGCGuard guard(GarbageCollector::get());
        Mesh* mesh = asset.getOrLoadRootObject<Mesh>();
        Asset* environmentAsset = Context::get().getAssetManager().getAsset(PreviewAssets::kSkyEnvironmentMap);
        TextureCube* environmentMap = environmentAsset ? environmentAsset->getOrLoadRootObject<TextureCube>() : nullptr;
        if (!mesh || !environmentMap)
            return std::unique_ptr<Task>();
        std::vector<Texture*> textures;
        textures.emplace_back(environmentMap);
        for (uint32_t i = 0; i < mesh->getMaterialCount(); ++i)
            if (Material* material = mesh->getMaterial(i); material && !collectMaterialTextures(*material, textures))
                return std::unique_ptr<Task>();
        return std::unique_ptr<Task>(std::make_unique<ThumbnailSceneTask>([mesh, environmentMap]() mutable
        {
            auto renderer = std::make_unique<ThumbnailSceneRenderer>(*environmentMap);
            Entity* entity = renderer->getScene().createEntity("Mesh");
            if (auto* staticMesh = dynamic_cast<StaticMesh*>(mesh))
                entity->addComponent<StaticMeshRenderer>()->setMesh(staticMesh);
            else if (auto* skeletalMesh = dynamic_cast<SkeletalMesh*>(mesh))
                entity->addComponent<SkeletalMeshRenderer>()->setMesh(skeletalMesh);
            else
                return std::unique_ptr<ThumbnailSceneRenderer>();
            renderer->frameBounds(mesh->getOrUpdateBounds().getSphere());
            return renderer;
        }, std::move(textures), mesh, std::move(assetLifetime)));
    }

    bool MeshThumbnailGenerator::canGenerate(Asset& asset) const
    {
        return !asset.isDirty();
    }
}
