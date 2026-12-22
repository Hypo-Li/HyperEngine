#include "EntityCreation.h"
#include "../SceneSelection.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Common/LogSystem.h>
#include <Core/Serialization/BinaryLoader.h>
#include <Core/Serialization/BinarySaver.h>
#include <Core/Serialization/SerializeContext.h>
#include <Core/Serialization/Serializer.h>
#include <Engine/Context.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>

#include <cassert>
#include <vector>

namespace hyp::ed
{
    Entity* createEntityWithUndo(
        Scene& scene,
        SceneSelection& selection,
        UndoStack& undoStack,
        HString name,
        const std::function<void(Entity&)>& setup
    )
    {
        Entity* entity = scene.createEntity(name);
        if (setup)
            setup(*entity);

        Guid entityGuid = entity->getGuid();
        Guid parentGuid = entity->getParent() ? entity->getParent()->getGuid() : Guid();
        selection.selectOnly(entityGuid);

        SerializeContext saveContext(false, entityGuid);
        BinarySaver saver;
        Serializer saveSerializer(saver, saveContext);
        Object* rootObject = entity;
        saveSerializer.serializeObject(rootObject);

        std::vector<uint8_t> bodyData = saver.pack();
        std::vector<AssetImportEntry> importEntries = saveContext.getImportEntries();
        std::vector<AssetExportEntry> exportEntries = saveContext.getExportEntries();
        std::vector<uint8_t> bulkSection = saveContext.getBulkSection();

        // Scene 按 guid 现查, 不直接捕获指针——Play/Stop 会把当前场景整个销毁重建
        Guid sceneGuid = scene.getGuid();
        undoStack.push("Create Entity",
            [selection = &selection, sceneGuid, entityGuid]()
            {
                selection->setSelected(entityGuid, false);
                Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                assert(scenePtr);
                Entity* entity = scenePtr->findEntity(entityGuid);
                assert(entity);
                scenePtr->destroyEntity(entity, false);
            },
            [selection = &selection, sceneGuid, entityGuid, parentGuid, bodyData, importEntries, exportEntries, bulkSection]()
            {
                Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                assert(scenePtr);

                scenePtr->flushPendingDestroy();
                SerializeContext loadContext(true, entityGuid);
                loadContext.setImportEntries(importEntries);
                loadContext.setExportEntries(exportEntries);
                loadContext.setBulkSection(bulkSection);
                loadContext.registerKnownObject(scenePtr->getGuid(), scenePtr);
                if (Entity* parent = scenePtr->findEntity(parentGuid))
                    loadContext.registerKnownObject(parent->getTransform().getGuid(), &parent->getTransform());

                AssetManager& assetManager = Context::get().getAssetManager();
                for (const AssetImportEntry& importEntry : importEntries)
                {
                    if (loadContext.isKnownObject(importEntry.guid))
                        continue;
                    // 引用的资产可能在创建之后又被删了, 查不到就注册空指针让引用退化成空
                    Asset* asset = assetManager.getAsset(importEntry.guid);
                    if (!asset)
                        LOG_WARN("Create Entity redo: referenced asset {} no longer exists, reference will be empty", importEntry.guid.toString());
                    loadContext.registerKnownObject(importEntry.guid, asset ? asset->getOrLoadRootObject() : nullptr);
                }

                BinaryLoader loader;
                loader.unpack(bodyData);
                Serializer loadSerializer(loader, loadContext);
                Object* restoredObject = nullptr;
                loadSerializer.serializeObject(restoredObject);
                Entity* restoredEntity = static_cast<Entity*>(restoredObject);
                scenePtr->registerEntity(restoredEntity);
                selection->selectOnly(entityGuid);
            });

        return entity;
    }
}
