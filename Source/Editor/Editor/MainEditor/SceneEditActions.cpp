#include "SceneEditActions.h"
#include "EntityCreation.h"
#include "../ComponentRef.h"
#include "../SceneSelection.h"
#include "../PropertyEditor/PropertyValue.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Common/LogSystem.h>
#include <Core/Serialization/BinaryLoader.h>
#include <Core/Serialization/BinarySaver.h>
#include <Core/Serialization/CopyContext.h>
#include <Core/Serialization/Copier.h>
#include <Core/Serialization/SerializeContext.h>
#include <Core/Serialization/Serializer.h>
#include <Engine/Component/Prefab/PrefabInstance.h>
#include <Engine/Context.h>
#include <Engine/Framework/Component.h>
#include <Engine/Framework/Prefab.h>
#include <Engine/Framework/Scene.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <memory>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace hyp::ed
{
    Scene* findScene(Guid sceneGuid)
    {
        // Scene 按 guid 现查, 不直接捕获指针——Play/Stop 会把当前场景整个销毁重建, 捕获的
        // Scene* 到那时候就是悬空指针, 见 ComponentRef.h 的注释。
        Scene* scene = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
        assert(scene);
        return scene;
    }

    namespace
    {
        constexpr size_t kAppendIndex = std::numeric_limits<size_t>::max();

        struct PrefabSubtreeNode
        {
            Class* nodeClass = nullptr;
            Guid runtimeId;
            Guid ownerEntityId;
            std::optional<Guid> templateId;
            bool added = false;
        };

        Object* resolvePrefabSubtreeNode(Scene& scene, const PrefabSubtreeNode& node)
        {
            Entity* owner = scene.findEntity(node.ownerEntityId);
            if (!owner)
                return nullptr;
            if (node.nodeClass->isDerivedFrom(Entity::staticClass()))
                return owner->getGuid() == node.runtimeId ? owner : nullptr;
            return owner->getComponent(node.nodeClass, node.runtimeId);
        }

        void capturePrefabSubtree(PrefabInstance& instance, Entity* root,
            std::vector<PrefabSubtreeNode>& nodes, std::vector<PrefabInstance::Override>& overrides)
        {
            std::unordered_set<Guid> templateIds;
            auto collect = [&](auto&& self, Entity* entity) -> void
            {
                auto entityId = instance.findTemplateNodeId(entity);
                const bool entityAdded = instance.isNodeAdded(entity);
                if (entityId || entityAdded)
                    nodes.push_back({ entity->getClass(), entity->getGuid(), entity->getGuid(), entityId, entityAdded });
                if (entityId)
                {
                    templateIds.insert(*entityId);
                    if (auto transformId = instance.findTemplateTransformId(entity))
                        templateIds.insert(*transformId);
                }
                for (Component* const& component : entity->getAllComponents())
                {
                    auto componentId = instance.findTemplateNodeId(component);
                    const bool componentAdded = instance.isNodeAdded(component);
                    if (componentId || componentAdded)
                        nodes.push_back({ component->getClass(), component->getGuid(), entity->getGuid(), componentId, componentAdded });
                    if (componentId)
                        templateIds.insert(*componentId);
                }
                for (size_t i = 0; i < entity->getChildCount(); ++i)
                    self(self, entity->getChild(i));
            };
            collect(collect, root);
            for (const auto& entry : instance.getOverrides())
                if (templateIds.contains(entry.templateNodeId))
                    overrides.push_back(entry);
        }

        void removePrefabSubtree(Scene& scene, PrefabInstance& instance, const std::vector<PrefabSubtreeNode>& nodes)
        {
            for (auto it = nodes.rbegin(); it != nodes.rend(); ++it)
            {
                Object* node = resolvePrefabSubtreeNode(scene, *it);
                if (it->added && node)
                    instance.unmarkNodeAdded(node);
                if (it->templateId && instance.resolveNode(*it->templateId) == node && node)
                    instance.removeNode(*it->templateId);
            }
        }

        void restorePrefabSubtree(Scene& scene, PrefabInstance& instance,
            const std::vector<PrefabSubtreeNode>& nodes, const std::vector<PrefabInstance::Override>& overrides)
        {
            std::unordered_set<Guid> restoredIds;
            for (const auto& entry : nodes)
            {
                Object* node = resolvePrefabSubtreeNode(scene, entry);
                if (node && entry.templateId)
                {
                    instance.mapNode(*entry.templateId, node);
                    restoredIds.insert(*entry.templateId);
                    if (node->getClass()->isDerivedFrom(Entity::staticClass()))
                        if (auto id = instance.findTemplateTransformId(static_cast<Entity*>(node)))
                            restoredIds.insert(*id);
                }
            }
            for (const auto& entry : overrides)
                if (restoredIds.contains(entry.templateNodeId))
                    instance.addOverride(entry.templateNodeId, entry.propertyName);
            for (const auto& entry : nodes)
            {
                Object* node = resolvePrefabSubtreeNode(scene, entry);
                if (node && entry.added && !instance.markNodeAdded(node))
                    LOG_WARN("Failed to restore Prefab added node");
            }
        }

        bool setPrefabAddedNodes(Scene& scene, PrefabInstance& instance,
            const std::vector<PrefabSubtreeNode>& nodes, bool added)
        {
            std::vector<Object*> resolved;
            resolved.reserve(nodes.size());
            for (const auto& entry : nodes)
            {
                Object* node = resolvePrefabSubtreeNode(scene, entry);
                if (!node || instance.isNodeAdded(node) == added)
                    return false;
                resolved.push_back(node);
            }
            if (!added)
            {
                for (auto it = resolved.rbegin(); it != resolved.rend(); ++it)
                    instance.unmarkNodeAdded(*it);
                return true;
            }
            size_t marked = 0;
            for (Object* node : resolved)
            {
                if (!instance.markNodeAdded(node))
                {
                    while (marked > 0)
                        instance.unmarkNodeAdded(resolved[--marked]);
                    return false;
                }
                ++marked;
            }
            return true;
        }

        struct EntityMove
        {
            Guid entityId;
            Guid oldParentId;
            Guid newParentId;
            size_t oldSiblingIndex;
            size_t newSiblingIndex;
            // 只在 Entity 是根的时候有意义(空 = 未归档); 挂到别的 Entity 下会自动取消归档,
            // 所以 undo 不能指望归档关系自己回来
            HString oldFolder;
            HString newFolder;
            std::optional<Guid> prefabAncestorGuid;
            Guid overrideInstanceId;
            Guid overrideTransformId;
            std::array<bool, 4> oldOverrides{};
            std::array<bool, 4> newOverrides{};
            std::vector<PrefabInstance::Override> removedOverrides;
            std::vector<PrefabSubtreeNode> removedNodes;
            double3 oldLocalPosition{};
            double3 newLocalPosition{};
            Quaternion oldLocalRotation{};
            Quaternion newLocalRotation{};
            float3 oldLocalScale{};
            float3 newLocalScale{};
            bool hasPrefabParentEdit = false;
        };

        const std::array<HString, 4> kTransformOverrideNames = {
            "Parent"_hs, "Local Position"_hs, "Local Rotation"_hs, "Local Scale"_hs
        };

        void setMoveOverrides(const EntityMove& entry, bool forward)
        {
            auto* instance = static_cast<PrefabInstance*>(
                PrefabInstance::staticClass()->findByGuid(entry.overrideInstanceId));
            if (!instance)
                return;
            const auto& states = forward ? entry.newOverrides : entry.oldOverrides;
            for (size_t i = 0; i < kTransformOverrideNames.size(); ++i)
            {
                if (states[i])
                    instance->addOverride(entry.overrideTransformId, kTransformOverrideNames[i]);
                else
                    instance->removeOverride(entry.overrideTransformId, kTransformOverrideNames[i]);
            }
        }

        struct FolderMove
        {
            HString name;
            HString oldParent;
            size_t oldIndex;
            HString newParent;
            size_t newIndex;
        };

        struct MoveSnapshot
        {
            Guid sceneGuid;
            std::vector<EntityMove> entityMoves;
            std::vector<FolderMove> folderMoves;
        };

        std::vector<EntityMove> applyEntityMoves(Scene& scene, std::span<const Guid> topLevelIds, Guid newParentId, HString targetFolder, size_t targetIndex)
        {
            std::vector<EntityMove> changed;
            changed.reserve(topLevelIds.size());

            Entity* newParent = newParentId.isValid() ? scene.findEntity(newParentId) : nullptr;

            // 成为根的时候才有归档的概念; 目标 Folder 不存在就当未归档
            const HString destinationFolder = (!newParent && scene.findFolder(targetFolder)) ? targetFolder : HString();

            // targetIndex 是放下之前那一刻的下标, 被拖的实体里已经在目标容器(同一个父节点, 或者同一个
            // Folder/未归档根序列)里、并且排在目标位置之前的会先被摘走, 目标位置要相应前移
            auto isInDestination = [&](Entity* entity)
            {
                return entity->getParent() == newParent && (newParent || scene.getFolderOfEntity(entity) == destinationFolder);
            };
            size_t baseIndex = targetIndex;
            if (targetIndex != kAppendIndex)
            {
                for (Guid entityId : topLevelIds)
                {
                    Entity* entity = scene.findEntity(entityId);
                    if (entity && isInDestination(entity) && entity->getSiblingIndex() < targetIndex)
                        --baseIndex;
                }
            }

            size_t placedCount = 0;
            for (Guid entityId : topLevelIds)
            {
                Entity* entity = scene.findEntity(entityId);
                if (!entity)
                    continue;

                Entity* oldParent = entity->getParent();
                Guid oldParentId = oldParent ? oldParent->getGuid() : Guid();
                size_t oldSiblingIndex = entity->getSiblingIndex();
                HString oldFolder = scene.getFolderOfEntity(entity);
                const double3 oldLocalPosition = entity->getTransform().getLocalPosition();
                const Quaternion oldLocalRotation = entity->getTransform().getLocalRotation();
                const float3 oldLocalScale = entity->getTransform().getLocalScale();

                Entity* prefabAncestor = nullptr;
                PrefabInstance* prefabInstance = nullptr;
                for (Entity* ancestor = entity->getComponent<PrefabInstance>() ? nullptr : oldParent;
                    ancestor; ancestor = ancestor->getParent())
                {
                    if (PrefabInstance* instance = ancestor->getComponent<PrefabInstance>())
                    {
                        prefabAncestor = ancestor;
                        prefabInstance = instance;
                        break;
                    }
                }
                std::optional<Guid> templateNodeId;
                std::optional<Guid> templateTransformId;
                std::array<bool, 4> oldOverrides{};
                std::vector<PrefabInstance::Override> removedOverrides;
                if (prefabInstance)
                {
                    templateNodeId = prefabInstance->findTemplateNodeId(entity);
                    templateTransformId = prefabInstance->findTemplateTransformId(entity);
                    if (templateTransformId)
                        for (size_t i = 0; i < kTransformOverrideNames.size(); ++i)
                            oldOverrides[i] = prefabInstance->isOverridden(*templateTransformId, kTransformOverrideNames[i]);
                    for (const auto& entry : prefabInstance->getOverrides())
                        if ((templateNodeId && entry.templateNodeId == *templateNodeId) ||
                            (templateTransformId && entry.templateNodeId == *templateTransformId))
                            removedOverrides.emplace_back(entry);
                }

                // 父节点变了才需要 setParent(), 它自带循环检测(目标是自己/自己的后代会被拒绝),
                // 返回 false 就跳过这一个, 不影响这批里的其它实体, 也不产生 undo 记录; 父节点没变
                // 就只是在同级里挪位置
                const bool parentChanged = oldParent != newParent;
                if (parentChanged && !entity->setParent(newParent, ReparentMode::Keep_World))
                    continue;

                bool folderChanged = false;
                if (!newParent && scene.getFolderOfEntity(entity) != destinationFolder)
                {
                    scene.moveEntityToFolder(entity, destinationFolder);
                    folderChanged = true;
                }

                entity->setSiblingIndex(targetIndex == kAppendIndex ? kAppendIndex : baseIndex + placedCount);
                ++placedCount;
                const size_t newSiblingIndex = entity->getSiblingIndex();
                if (!parentChanged && !folderChanged && newSiblingIndex == oldSiblingIndex)
                    continue;

                std::optional<Guid> prefabAncestorGuid;
                std::vector<PrefabSubtreeNode> removedNodes;
                bool insidePrefabMove = false;
                if (parentChanged && prefabInstance)
                {
                    bool stillConnected = false;
                    for (Entity* ancestor = entity; ancestor; ancestor = ancestor->getParent())
                    {
                        if (ancestor == prefabAncestor)
                        {
                            stillConnected = true;
                            break;
                        }
                    }
                    if (!stillConnected)
                    {
                        removedOverrides.clear();
                        capturePrefabSubtree(*prefabInstance, entity, removedNodes, removedOverrides);
                        if (!removedNodes.empty())
                        {
                            removePrefabSubtree(scene, *prefabInstance, removedNodes);
                            prefabAncestorGuid = prefabAncestor->getGuid();
                        }
                    }
                    else if (templateNodeId && templateTransformId)
                    {
                        insidePrefabMove = true;
                        prefabInstance->addOverride(*templateTransformId, "Parent"_hs);
                        if (oldLocalPosition != entity->getTransform().getLocalPosition())
                            prefabInstance->addOverride(*templateTransformId, "Local Position"_hs);
                        if (oldLocalRotation != entity->getTransform().getLocalRotation())
                            prefabInstance->addOverride(*templateTransformId, "Local Rotation"_hs);
                        if (oldLocalScale != entity->getTransform().getLocalScale())
                            prefabInstance->addOverride(*templateTransformId, "Local Scale"_hs);
                    }
                }

                changed.push_back({ entityId, oldParentId, newParentId, oldSiblingIndex, newSiblingIndex, oldFolder, destinationFolder, prefabAncestorGuid });
                EntityMove& move = changed.back();
                move.removedOverrides = std::move(removedOverrides);
                move.removedNodes = std::move(removedNodes);
                if (insidePrefabMove)
                {
                    move.hasPrefabParentEdit = true;
                    move.overrideInstanceId = prefabInstance->getGuid();
                    move.overrideTransformId = *templateTransformId;
                    move.oldOverrides = oldOverrides;
                    for (size_t i = 0; i < kTransformOverrideNames.size(); ++i)
                        move.newOverrides[i] = prefabInstance->isOverridden(*templateTransformId, kTransformOverrideNames[i]);
                    move.oldLocalPosition = oldLocalPosition;
                    move.oldLocalRotation = oldLocalRotation;
                    move.oldLocalScale = oldLocalScale;
                    move.newLocalPosition = entity->getTransform().getLocalPosition();
                    move.newLocalRotation = entity->getTransform().getLocalRotation();
                    move.newLocalScale = entity->getTransform().getLocalScale();
                }
            }
            return changed;
        }

        void undoEntityMoves(Scene& scene, std::span<const EntityMove> moves)
        {
            // 倒序: oldSiblingIndex 是挂接这一个之前那一刻记下的, 那时前面几个已经被挪走了
            for (auto it = moves.rbegin(); it != moves.rend(); ++it)
            {
                const EntityMove& entry = *it;
                Entity* entity = scene.findEntity(entry.entityId);
                if (!entity)
                    continue;
                Entity* oldParent = entry.oldParentId.isValid() ? scene.findEntity(entry.oldParentId) : nullptr;
                entity->setParent(oldParent, ReparentMode::Keep_World);
                if (!oldParent)
                    scene.moveEntityToFolder(entity, entry.oldFolder);
                entity->setSiblingIndex(entry.oldSiblingIndex);
                if (entry.hasPrefabParentEdit)
                {
                    entity->getTransform().setLocalTransform(entry.oldLocalPosition, entry.oldLocalRotation, entry.oldLocalScale);
                    setMoveOverrides(entry, false);
                }

                if (entry.prefabAncestorGuid)
                {
                    Entity* ancestorEntity = scene.findEntity(*entry.prefabAncestorGuid);
                    PrefabInstance* instance = ancestorEntity ? ancestorEntity->getComponent<PrefabInstance>() : nullptr;
                    if (instance)
                        restorePrefabSubtree(scene, *instance, entry.removedNodes, entry.removedOverrides);
                }
            }
        }

        void redoEntityMoves(Scene& scene, std::span<const EntityMove> moves)
        {
            for (const EntityMove& entry : moves)
            {
                Entity* entity = scene.findEntity(entry.entityId);
                if (!entity)
                    continue;
                Entity* newParent = entry.newParentId.isValid() ? scene.findEntity(entry.newParentId) : nullptr;
                entity->setParent(newParent, ReparentMode::Keep_World);
                if (!newParent)
                    scene.moveEntityToFolder(entity, entry.newFolder);
                entity->setSiblingIndex(entry.newSiblingIndex);
                if (entry.hasPrefabParentEdit)
                {
                    entity->getTransform().setLocalTransform(entry.newLocalPosition, entry.newLocalRotation, entry.newLocalScale);
                    setMoveOverrides(entry, true);
                }

                if (entry.prefabAncestorGuid)
                {
                    Entity* ancestorEntity = scene.findEntity(*entry.prefabAncestorGuid);
                    PrefabInstance* instance = ancestorEntity ? ancestorEntity->getComponent<PrefabInstance>() : nullptr;
                    if (instance)
                        removePrefabSubtree(scene, *instance, entry.removedNodes);
                }
            }
        }

        void placeFolder(Scene& scene, HString name, HString parentName, size_t index)
        {
            if (scene.getParentFolder(name) != parentName)
                scene.moveFolderToFolder(name, parentName);
            scene.moveFolder(name, index);
        }

        std::vector<FolderMove> applyFolderMoves(Scene& scene, std::span<const HString> topLevelNames, HString newParent, size_t targetIndex)
        {
            // targetIndex 是放下之前那一刻的下标, 同一个父级里被拖的 Folder 排在目标位置之前的会先被摘走
            size_t baseIndex = targetIndex;
            if (targetIndex != kAppendIndex)
            {
                for (HString name : topLevelNames)
                {
                    if (scene.findFolder(name) && scene.getParentFolder(name) == newParent && scene.getFolderIndex(name) < targetIndex)
                        --baseIndex;
                }
            }

            std::vector<FolderMove> changed;
            size_t placedCount = 0;
            for (HString name : topLevelNames)
            {
                if (!scene.findFolder(name))
                    continue;

                const HString oldParent = scene.getParentFolder(name);
                const size_t oldIndex = scene.getFolderIndex(name);
                if (oldParent != newParent && !scene.moveFolderToFolder(name, newParent))
                    continue;

                scene.moveFolder(name, targetIndex == kAppendIndex ? kAppendIndex : baseIndex + placedCount);
                ++placedCount;
                const size_t newIndex = scene.getFolderIndex(name);
                if (oldParent == newParent && newIndex == oldIndex)
                    continue;

                changed.push_back({ name, oldParent, oldIndex, newParent, newIndex });
            }
            return changed;
        }

        void undoFolderMoves(Scene& scene, std::span<const FolderMove> moves)
        {
            for (auto it = moves.rbegin(); it != moves.rend(); ++it)
                placeFolder(scene, it->name, it->oldParent, it->oldIndex);
        }

        void redoFolderMoves(Scene& scene, std::span<const FolderMove> moves)
        {
            for (const FolderMove& entry : moves)
                placeFolder(scene, entry.name, entry.newParent, entry.newIndex);
        }

        struct PrefabNodeMapping
        {
            Guid templateNodeId;
            Class* runtimeClass;
            Guid runtimeGuid;
        };

        struct DeletedEntity
        {
            Guid entityGuid;
            Guid parentEntityGuid;
            size_t siblingIndex;
            HString folderName;
            std::optional<Guid> prefabAncestorGuid;
            std::vector<PrefabNodeMapping> prefabNodeMappings;
            std::vector<Guid> childGuids;
            std::vector<uint8_t> bodyData;
            std::vector<AssetImportEntry> importEntries;
            std::vector<AssetExportEntry> exportEntries;
            std::vector<uint8_t> bulkSection;
        };

        struct DeletedFolder
        {
            HString name;
            HString parentName;
            size_t index;
            std::vector<HString> childFolders;
            std::vector<Guid> memberIds;
        };

        DeletedEntity captureAndDestroyEntity(Scene& scene, Entity* entity)
        {
            DeletedEntity deleted;
            deleted.entityGuid = entity->getGuid();
            Entity* parentEntity = entity->getParent();
            deleted.parentEntityGuid = parentEntity ? parentEntity->getGuid() : Guid();
            deleted.siblingIndex = entity->getSiblingIndex();
            deleted.folderName = scene.getFolderOfEntity(entity);

            // destroyEntity(entity, false) 会把这些子节点重新挂到 entity 原来的 parent 下面
            // (是 root 就挂回 root)——这是绝大多数 DCC/引擎删除节点的默认行为, 但也意味着
            // "撤销删除"不能只管恢复 entity 自己, 还得把这些子节点重新收回来, 所以要在真正
            // 删除之前先把它们的 Guid 记下来。
            deleted.childGuids.reserve(entity->getChildCount());
            for (size_t i = 0; i < entity->getChildCount(); ++i)
                deleted.childGuids.push_back(entity->getChild(i)->getGuid());

            // entity 自己持有 PrefabInstance 时, 删的是整个实例, 不算"实例内部节点被删",
            // 不需要 removeNode()——onUnregister() 自己会从 Prefab::mLiveInstances 摘除。
            // 只有 entity 是某个祖先实例追踪的节点时, 才需要保持 mNodeMap 和 removeNode()
            // 语义一致——entity 自己的 Components 会跟 entity 一起被销毁, 必须连同 entity
            // 自己一并摘掉, 只摘 entity 那一条会漏掉它身上每个 Component 各自的映射, 那些
            // 才是真正会变悬空的 Object*(entity 自己的映射摘不摘, 效果上都会因为 entity
            // 被销毁而失效, 但 Component 的映射如果不摘, 下次这个 Prefab 实例被序列化时
            // 会把悬空指针当活对象读)。
            Entity* prefabAncestor = nullptr;
            PrefabInstance* prefabInstance = nullptr;
            for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
            {
                if (PrefabInstance* instance = ancestor->getComponent<PrefabInstance>())
                {
                    prefabAncestor = ancestor;
                    prefabInstance = instance;
                    break;
                }
            }

            if (prefabInstance)
            {
                if (std::optional<Guid> templateNodeId = prefabInstance->findTemplateNodeId(entity))
                    deleted.prefabNodeMappings.push_back({ *templateNodeId, entity->getClass(), entity->getGuid() });
                for (Component* const& component : entity->getAllComponents())
                {
                    if (std::optional<Guid> templateNodeId = prefabInstance->findTemplateNodeId(component))
                        deleted.prefabNodeMappings.push_back({ *templateNodeId, component->getClass(), component->getGuid() });
                }
                if (!deleted.prefabNodeMappings.empty())
                    deleted.prefabAncestorGuid = prefabAncestor->getGuid();
            }

            // rootGuid 传 entity 自己的 Guid: 它自己、它的 Transform、它的 Components 都会被
            // 归到 export(Transform/Components 是 entity 的下级, 身体正常写进去)。owner Scene、
            // (如果有 parent 的话)parent 的 Transform、以及 entity 自己 Transform.Children 里
            // 那些子节点的 Transform, 都不是这棵树的一部分, 会被归到 import——都不是真正的
            // Asset, undo 时直接把这些活对象喂给 registerKnownObject()。其它引用(组件上的
            // Mesh/Material 这类)才是真正的外部 Asset, 交给 AssetManager 解析。
            SerializeContext saveContext(false, deleted.entityGuid);
            BinarySaver saver;
            Serializer saveSerializer(saver, saveContext);
            Object* rootObject = entity;
            saveSerializer.serializeObject(rootObject);

            deleted.bodyData = saver.pack();
            deleted.importEntries = saveContext.getImportEntries();
            deleted.exportEntries = saveContext.getExportEntries();
            deleted.bulkSection = saveContext.getBulkSection();

            for (const PrefabNodeMapping& mapping : deleted.prefabNodeMappings)
                prefabInstance->removeNode(mapping.templateNodeId);

            scene.destroyEntity(entity, false);
            return deleted;
        }

        void restoreDeletedEntity(Scene& scene, const DeletedEntity& deleted)
        {
            scene.flushPendingDestroy();
            Entity* parentEntity = deleted.parentEntityGuid.isValid() ? scene.findEntity(deleted.parentEntityGuid) : nullptr;

            SerializeContext loadContext(true, deleted.entityGuid);
            loadContext.setImportEntries(deleted.importEntries);
            loadContext.setExportEntries(deleted.exportEntries);
            loadContext.setBulkSection(deleted.bulkSection);

            // Scene、parent 的 Transform、以及删除时被顺带塞给 parent 的那些子节点的
            // Transform, 都是调用方(这里)已经知道具体是谁的活对象, 现查现注册, 不需要
            // 等下面那个"剩下的当资产解析"的循环再去反过来匹配它们是谁。
            loadContext.registerKnownObject(scene.getGuid(), &scene);
            if (parentEntity)
                loadContext.registerKnownObject(parentEntity->getTransform().getGuid(), &parentEntity->getTransform());
            for (Guid childGuid : deleted.childGuids)
            {
                if (Entity* child = scene.findEntity(childGuid))
                    loadContext.registerKnownObject(child->getTransform().getGuid(), &child->getTransform());
            }

            AssetManager& assetManager = Context::get().getAssetManager();
            for (const AssetImportEntry& importEntry : deleted.importEntries)
            {
                if (loadContext.isKnownObject(importEntry.guid))
                    continue;
                // 这个引用指向的资产可能在 Entity 被删除之后又被删掉了(资产删除现在还
                // 没有自己的 undo 记录)——查不到就注册一个 nullptr, 让这个引用退化成
                // 空引用, 不能假设它一定还在、断言崩掉。
                Asset* asset = assetManager.getAsset(importEntry.guid);
                if (!asset)
                    LOG_WARN("Delete Entity undo: referenced asset {} no longer exists, reference will be empty", importEntry.guid.toString());
                loadContext.registerKnownObject(importEntry.guid, asset ? asset->getOrLoadRootObject() : nullptr);
            }

            BinaryLoader loader;
            loader.unpack(deleted.bodyData);
            Serializer loadSerializer(loader, loadContext);
            Object* restoredObject = nullptr;
            loadSerializer.serializeObject(restoredObject);
            Entity* restoredEntity = static_cast<Entity*>(restoredObject);

            // 挂回原来的 parent、把原来的子节点重新收回来这两半, Transform::finalizeLoad()
            // 在 serializeObject() 内部已经处理好了(Parent/Children 都是正常反射属性,
            // 已经解析成上面注册的这些活对象; finalizeLoad 把 mChildren 里"当时"那份
            // 数据当真、反过来纠正每个子节点自己的 mParent, 见 Transform.cpp 的注释),
            // 这里不需要再手动 setParent 一次。
            scene.registerEntity(restoredEntity);
            scene.moveEntityToFolder(restoredEntity, deleted.folderName);
            restoredEntity->setSiblingIndex(deleted.siblingIndex);

            if (!deleted.prefabNodeMappings.empty())
            {
                Entity* ancestorEntity = scene.findEntity(*deleted.prefabAncestorGuid);
                assert(ancestorEntity);
                PrefabInstance* instance = ancestorEntity->getComponent<PrefabInstance>();
                assert(instance);
                for (const PrefabNodeMapping& mapping : deleted.prefabNodeMappings)
                {
                    Object* runtimeNode = mapping.runtimeClass->findByGuid(mapping.runtimeGuid);
                    assert(runtimeNode);
                    instance->mapNode(mapping.templateNodeId, runtimeNode);
                }
            }
        }

        void redoDeleteEntity(Scene& scene, const DeletedEntity& deleted)
        {
            Entity* entity = scene.findEntity(deleted.entityGuid);
            assert(entity);

            if (!deleted.prefabNodeMappings.empty())
            {
                Entity* ancestorEntity = scene.findEntity(*deleted.prefabAncestorGuid);
                assert(ancestorEntity);
                PrefabInstance* instance = ancestorEntity->getComponent<PrefabInstance>();
                assert(instance);
                for (const PrefabNodeMapping& mapping : deleted.prefabNodeMappings)
                    instance->removeNode(mapping.templateNodeId);
            }

            scene.destroyEntity(entity, false);
        }

        std::optional<DeletedFolder> captureAndRemoveFolder(Scene& scene, HString name)
        {
            const Scene::Folder* folder = scene.findFolder(name);
            if (!folder)
                return std::nullopt;

            DeletedFolder deleted;
            deleted.name = name;
            deleted.parentName = scene.getParentFolder(name);
            deleted.index = scene.getFolderIndex(name);
            deleted.childFolders = folder->childFolders;
            deleted.memberIds.reserve(folder->entities.size());
            for (const Entity* member : folder->entities)
                deleted.memberIds.push_back(member->getGuid());

            scene.removeFolder(name);
            return deleted;
        }

        void restoreDeletedFolder(Scene& scene, const DeletedFolder& deleted)
        {
            scene.createFolder(deleted.name, deleted.parentName);
            scene.moveFolder(deleted.name, deleted.index);
            for (HString childFolder : deleted.childFolders)
                scene.moveFolderToFolder(childFolder, deleted.name);
            for (Guid memberId : deleted.memberIds)
            {
                if (Entity* member = scene.findEntity(memberId))
                    scene.moveEntityToFolder(member, deleted.name);
            }
        }

        void collectSubtree(Entity* entity, std::vector<Entity*>& out)
        {
            out.push_back(entity);
            for (size_t childIndex = 0; childIndex < entity->getChildCount(); ++childIndex)
                collectSubtree(entity->getChild(childIndex), out);
        }

        std::vector<Guid> collectSelectedEntityIds(const Scene& scene, const SceneSelection& selection)
        {
            const std::unordered_set<Guid>& selectedIds = selection.getSelectedEntityIds();
            std::vector<Guid> result(selectedIds.begin(), selectedIds.end());
            for (HString folderName : selection.getSelectedFolders())
                appendFolderEntityIds(scene, folderName, result);
            return result;
        }

        struct VisibilityChange
        {
            Guid entityId;
            bool previousVisible = true;
        };

        void collectSubtreeVisibilityChanges(
            Entity* entity,
            bool targetVisible,
            std::unordered_set<Guid>& visited,
            std::vector<VisibilityChange>& changes)
        {
            if (!entity || !visited.insert(entity->getGuid()).second)
                return;

            if (entity->isVisibleInEditor() != targetVisible)
                changes.push_back(VisibilityChange{ entity->getGuid(), entity->isVisibleInEditor() });

            for (size_t i = 0; i < entity->getChildCount(); ++i)
                collectSubtreeVisibilityChanges(entity->getChild(i), targetVisible, visited, changes);
        }

        void applyVisibilityWithUndo(
            Scene& scene,
            UndoStack& undoStack,
            const char* undoName,
            std::vector<VisibilityChange> changes,
            bool targetVisible)
        {
            if (changes.empty())
                return;

            for (const VisibilityChange& change : changes)
            {
                if (Entity* entity = scene.findEntity(change.entityId))
                    entity->setVisibleInEditor(targetVisible);
            }

            const Guid sceneGuid = scene.getGuid();
            auto sharedChanges = std::make_shared<std::vector<VisibilityChange>>(std::move(changes));
            undoStack.push(undoName,
                [sceneGuid, sharedChanges]()
                {
                    Scene* targetScene = findScene(sceneGuid);
                    if (!targetScene)
                        return;
                    for (const VisibilityChange& change : *sharedChanges)
                    {
                        if (Entity* entity = targetScene->findEntity(change.entityId))
                            entity->setVisibleInEditor(change.previousVisible);
                    }
                },
                [sceneGuid, sharedChanges, targetVisible]()
                {
                    Scene* targetScene = findScene(sceneGuid);
                    if (!targetScene)
                        return;
                    for (const VisibilityChange& change : *sharedChanges)
                    {
                        if (Entity* entity = targetScene->findEntity(change.entityId))
                            entity->setVisibleInEditor(targetVisible);
                    }
                });
        }

        void collectFolderTree(const Scene& scene, HString folderName, EntityClipboard::FolderNode& node)
        {
            node.name = folderName;
            if (const Scene::Folder* folder = scene.findFolder(folderName))
            {
                for (HString childName : folder->childFolders)
                    collectFolderTree(scene, childName, node.children.emplace_back());
            }
        }

        struct CreatedFolder
        {
            HString name;
            HString parentName;
            size_t index;
        };

        void createFolderTree(Scene& scene, const EntityClipboard::FolderNode& node, HString parentName, std::vector<CreatedFolder>& created)
        {
            const HString finalName = scene.createFolder(node.name, parentName);
            if (finalName.empty())
                return;

            created.push_back({ finalName, parentName, scene.getFolderIndex(finalName) });
            for (const EntityClipboard::FolderNode& child : node.children)
                createFolderTree(scene, child, finalName, created);
        }

        struct PasteSnapshot
        {
            Guid sceneGuid;
            std::vector<Guid> rootIds;
            std::vector<HString> rootFolderNames;
            std::vector<Guid> entityIdsChildrenFirst;
            std::vector<CreatedFolder> folders;
            std::vector<DeletedEntity> deleted;
            bool entitiesCaptured = false;
        };

        struct PrefabEntitySnapshot
        {
            Guid entityId;
            size_t siblingIndex;
            HString folderName;
            std::vector<uint8_t> body;
            std::vector<AssetImportEntry> imports;
            std::vector<AssetExportEntry> exports;
            std::vector<uint8_t> bulk;
        };

        struct PrefabInstantiationSnapshot
        {
            Guid sceneId;
            Guid rootId;
            std::vector<PrefabEntitySnapshot> entities;
        };

        struct DeletedPrefabTracking
        {
            Guid instanceId;
            std::vector<PrefabSubtreeNode> nodes;
            std::vector<PrefabInstance::Override> overrides;
        };

        struct DeleteSnapshot
        {
            Guid sceneGuid;
            std::vector<Guid> rootIds;
            std::vector<Guid> selectedIds;
            std::vector<DeletedFolder> folders;
            std::vector<DeletedPrefabTracking> prefabTracking;
            PrefabInstantiationSnapshot subtree;
        };

        void capturePrefabInstantiation(Entity* root, PrefabInstantiationSnapshot& snapshot)
        {
            std::vector<Entity*> entities;
            collectSubtree(root, entities);
            for (Entity* entity : entities)
            {
                PrefabEntitySnapshot& entry = snapshot.entities.emplace_back();
                entry.entityId = entity->getGuid();
                entry.siblingIndex = entity->getSiblingIndex();
                entry.folderName = entity->getScene()->getFolderOfEntity(entity);
                SerializeContext context(false, entry.entityId);
                BinarySaver saver;
                Serializer serializer(saver, context);
                Object* object = entity;
                serializer.serializeObject(object);
                entry.body = saver.pack();
                entry.imports = context.getImportEntries();
                entry.exports = context.getExportEntries();
                entry.bulk = context.getBulkSection();
            }
        }

        bool restorePrefabInstantiation(Scene& scene, const PrefabInstantiationSnapshot& snapshot)
        {
            scene.flushPendingDestroy();
            for (const PrefabEntitySnapshot& entry : snapshot.entities)
            {
                for (const AssetExportEntry& exported : entry.exports)
                {
                    Class* clazz = Reflection::getClass(exported.className);
                    if (!clazz || clazz->findByGuid(exported.guid))
                    {
                        LOG_WARN("Restore entities: object {} is still alive or its class is unavailable", exported.guid.toString());
                        return false;
                    }
                }
            }
            std::vector<std::unique_ptr<SerializeContext>> contexts;
            std::unordered_map<Guid, Object*> objects;
            objects.emplace(scene.getGuid(), &scene);
            for (const PrefabEntitySnapshot& entry : snapshot.entities)
            {
                auto context = std::make_unique<SerializeContext>(true, entry.entityId);
                context->setImportEntries(entry.imports);
                context->setExportEntries(entry.exports);
                context->setBulkSection(entry.bulk);
                context->registerKnownObject(scene.getGuid(), &scene);
                context->constructAllObjects();
                for (const AssetExportEntry& exported : entry.exports)
                {
                    Class* clazz = Reflection::getClass(exported.className);
                    objects.emplace(exported.guid, clazz->findByGuid(exported.guid));
                }
                contexts.emplace_back(std::move(context));
            }

            AssetManager& assets = Context::get().getAssetManager();
            for (size_t i = 0; i < snapshot.entities.size(); ++i)
            {
                const PrefabEntitySnapshot& entry = snapshot.entities[i];
                SerializeContext& context = *contexts[i];
                for (const AssetImportEntry& imported : entry.imports)
                {
                    auto known = objects.find(imported.guid);
                    if (known != objects.end())
                        context.registerKnownObject(imported.guid, known->second);
                    else
                    {
                        Class* clazz = Reflection::getClass(imported.className);
                        Object* object = clazz ? clazz->findByGuid(imported.guid) : nullptr;
                        Asset* asset = object ? nullptr : assets.getAsset(imported.guid);
                        if (!object && asset)
                            object = asset->getOrLoadRootObject();
                        if (!object)
                            LOG_WARN("Restore entities: referenced object {} no longer exists", imported.guid.toString());
                        context.registerKnownObject(imported.guid, object);
                    }
                }
                BinaryLoader loader;
                loader.unpack(entry.body);
                Serializer serializer(loader, context);
                Object* restored = nullptr;
                serializer.serializeObject(restored);
            }
            for (const PrefabEntitySnapshot& entry : snapshot.entities)
                scene.registerEntity(static_cast<Entity*>(objects.at(entry.entityId)));
            for (const PrefabEntitySnapshot& entry : snapshot.entities)
                if (!entry.folderName.empty())
                    scene.moveEntityToFolder(static_cast<Entity*>(objects.at(entry.entityId)), entry.folderName);
            std::vector<const PrefabEntitySnapshot*> ordered;
            for (const PrefabEntitySnapshot& entry : snapshot.entities)
                ordered.push_back(&entry);
            std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b)
                { return a->siblingIndex < b->siblingIndex; });
            for (const PrefabEntitySnapshot* entry : ordered)
                static_cast<Entity*>(objects.at(entry->entityId))->setSiblingIndex(entry->siblingIndex);
            return true;
        }

        void destroySubtree(Scene& scene, Entity* root)
        {
            std::vector<Entity*> entities;
            collectSubtree(root, entities);
            for (Entity* entity : entities)
                if (PrefabInstance* instance = entity->getComponent<PrefabInstance>())
                    scene.unregisterComponentImmediate(instance);
            scene.destroyEntity(root, true);
        }
    }

    void createSceneEntityWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, Entity* parent)
    {
        createEntityWithUndo(scene, selection, undoStack, "Entity", [parent](Entity& entity)
        {
            if (parent)
                entity.setParent(parent, ReparentMode::Keep_Local);
            entity.getTransform().setLocalPosition(double3(0.0, 0.0, 0.0));
        });
    }

    Entity* instantiatePrefabWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack,
        Prefab& prefab, const double3& worldPosition)
    {
        Entity* root = prefab.instantiate(&scene);
        if (!root)
            return nullptr;
        root->getTransform().setWorldPosition(worldPosition);
        selection.selectOnly(root->getGuid());

        auto snapshot = std::make_shared<PrefabInstantiationSnapshot>();
        snapshot->sceneId = scene.getGuid();
        snapshot->rootId = root->getGuid();
        undoStack.push("Instantiate Prefab",
            [snapshot, selection = &selection]()
            {
                Scene& scene = *findScene(snapshot->sceneId);
                Entity* root = scene.findEntity(snapshot->rootId);
                if (!root)
                    return;
                if (snapshot->entities.empty())
                    capturePrefabInstantiation(root, *snapshot);
                selection->setSelected(snapshot->rootId, false);
                destroySubtree(scene, root);
            },
            [snapshot, selection = &selection]()
            {
                Scene& scene = *findScene(snapshot->sceneId);
                if (restorePrefabInstantiation(scene, *snapshot))
                    selection->selectOnly(snapshot->rootId);
            });
        return root;
    }

    void moveWithUndo(Scene& scene, UndoStack& undoStack,
        std::span<const Guid> entityIds, const std::optional<EntityMoveTarget>& entityDrop,
        std::span<const HString> folderNames, const std::optional<FolderMoveTarget>& folderDrop)
    {
        auto snapshot = std::make_shared<MoveSnapshot>();
        snapshot->sceneGuid = scene.getGuid();
        if (entityDrop)
            snapshot->entityMoves = applyEntityMoves(scene, entityIds, entityDrop->newParentId, entityDrop->folderName, entityDrop->index);
        if (folderDrop)
            snapshot->folderMoves = applyFolderMoves(scene, folderNames, folderDrop->newParentName, folderDrop->index);
        if (snapshot->entityMoves.empty() && snapshot->folderMoves.empty())
            return;
        undoStack.push("Move",
            [snapshot]()
            {
                Scene& scene = *findScene(snapshot->sceneGuid);
                undoFolderMoves(scene, snapshot->folderMoves);
                undoEntityMoves(scene, snapshot->entityMoves);
            },
            [snapshot]()
            {
                Scene& scene = *findScene(snapshot->sceneGuid);
                redoEntityMoves(scene, snapshot->entityMoves);
                redoFolderMoves(scene, snapshot->folderMoves);
            });
    }

    HString createFolderWithUndo(Scene& scene, UndoStack& undoStack, HString parentName)
    {
        const HString finalName = scene.createFolder("Folder", parentName);
        if (finalName.empty())
            return HString();

        const size_t index = scene.getFolderIndex(finalName);

        Guid sceneGuid = scene.getGuid();
        undoStack.push("Create Folder",
            [sceneGuid, finalName]()
            {
                Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                assert(scenePtr);
                scenePtr->removeFolder(finalName);
            },
            [sceneGuid, finalName, parentName, index]()
            {
                Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                assert(scenePtr);
                scenePtr->createFolder(finalName, parentName);
                scenePtr->moveFolder(finalName, index);
            });
        return finalName;
    }

    HString renameFolderWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, HString oldName, const std::string& newName)
    {
        if (!newName.empty() && scene.findFolder(oldName))
        {
            const HString finalName = scene.renameFolder(oldName, HString(newName));
            if (!finalName.empty() && finalName != oldName)
            {
                selection.replaceSelectedFolder(oldName, finalName);
                Guid sceneGuid = scene.getGuid();
                undoStack.push("Rename Folder",
                    [sceneGuid, oldName, finalName]()
                    {
                        Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                        assert(scenePtr);
                        scenePtr->renameFolder(finalName, oldName);
                    },
                    [sceneGuid, oldName, finalName]()
                    {
                        Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                        assert(scenePtr);
                        scenePtr->renameFolder(oldName, finalName);
                    });
                return finalName;
            }
        }

        return scene.findFolder(oldName) ? oldName : HString();
    }

    HString renameEntityWithUndo(Scene& scene, UndoStack& undoStack, Guid entityId, const std::string& newName)
    {
        Entity* entity = scene.findEntity(entityId);
        if (entity && !newName.empty() && newName != entity->getName().toStringView())
        {
            HString oldName = entity->getName();
            entity->setName(HString(newName));
            // makeUniqueName() 可能因为重名把它改写成带数字后缀的另一个名字, redo 要用这个
            // 实际生效的结果, 不能直接存用户输入的 newName。
            HString finalName = entity->getName();

            Guid sceneGuid = scene.getGuid();
            undoStack.push("Rename Entity",
                [sceneGuid, entityId, oldName]()
                {
                    Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                    assert(scenePtr);
                    Entity* entity = scenePtr->findEntity(entityId);
                    assert(entity);
                    entity->setName(oldName);
                },
                [sceneGuid, entityId, finalName]()
                {
                    Scene* scenePtr = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneGuid));
                    assert(scenePtr);
                    Entity* entity = scenePtr->findEntity(entityId);
                    assert(entity);
                    entity->setName(finalName);
                });
        }

        return entity ? entity->getName() : HString();
    }

    void addToPrefabWithUndo(Scene& scene, PrefabInstance& instance, std::span<Entity* const> selected, UndoStack& undoStack)
    {
        std::vector<PrefabSubtreeNode> nodes;
        for (Entity* entity : selected)
            nodes.push_back({ entity->getClass(), entity->getGuid(), entity->getGuid(), std::nullopt, true });
        if (!setPrefabAddedNodes(scene, instance, nodes, true))
            return;
        const Guid instanceId = instance.getGuid();
        const Guid sceneId = scene.getGuid();
        auto setAdded = [instanceId, sceneId, nodes](bool value)
        {
            auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
            auto* scene = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneId));
            if (instance && scene && !setPrefabAddedNodes(*scene, *instance, nodes, value))
                LOG_WARN("Failed to restore Prefab added nodes");
        };
        undoStack.push("Add to Prefab", [setAdded]() { setAdded(false); }, [setAdded]() { setAdded(true); });
    }

    void removeFromPrefabWithUndo(Scene& sceneRef, PrefabInstance& instanceRef, std::span<Entity* const> selected, UndoStack& undoStack)
    {
        Scene* scene = &sceneRef;
        PrefabInstance* ancestorInstance = &instanceRef;
        std::vector<PrefabSubtreeNode> nodes;
        std::vector<PrefabInstance::Override> overrides;
        std::unordered_set<Guid> seen;
        for (Entity* selectedEntity : selected)
        {
            std::vector<PrefabSubtreeNode> subtree;
            std::vector<PrefabInstance::Override> subtreeOverrides;
            capturePrefabSubtree(*ancestorInstance, selectedEntity, subtree, subtreeOverrides);
            for (const auto& node : subtree)
            {
                if (seen.insert(node.runtimeId).second)
                    nodes.push_back(node);
            }
            for (const auto& entry : subtreeOverrides)
            {
                const bool exists = std::any_of(overrides.begin(), overrides.end(),
                    [&](const PrefabInstance::Override& o)
                    {
                        return o.templateNodeId == entry.templateNodeId && o.propertyName == entry.propertyName;
                    });
                if (!exists)
                    overrides.push_back(entry);
            }
        }
        if (!nodes.empty())
        {
            removePrefabSubtree(*scene, *ancestorInstance, nodes);
            const Guid instanceId = ancestorInstance->getGuid();
            const Guid sceneId = scene->getGuid();
            auto toggle = [instanceId, sceneId, nodes = std::move(nodes), overrides = std::move(overrides)](bool restore)
            {
                auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
                auto* scene = static_cast<Scene*>(Scene::staticClass()->findByGuid(sceneId));
                if (!instance || !scene)
                    return;
                if (restore)
                    restorePrefabSubtree(*scene, *instance, nodes, overrides);
                else
                    removePrefabSubtree(*scene, *instance, nodes);
            };
            undoStack.push("Remove from Prefab",
                [toggle]() { toggle(true); },
                [toggle]() { toggle(false); });
        }
    }

    void appendFolderEntityIds(const Scene& scene, HString folderName, std::vector<Guid>& out)
    {
        const Scene::Folder* folder = scene.findFolder(folderName);
        if (!folder)
            return;

        for (const Entity* member : folder->entities)
            out.push_back(member->getGuid());
        for (HString childName : folder->childFolders)
            appendFolderEntityIds(scene, childName, out);
    }

    void deleteWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, std::span<const Guid> entityIds, std::span<const HString> folderNames)
    {
        auto snapshot = std::make_shared<DeleteSnapshot>();
        snapshot->sceneGuid = scene.getGuid();
        std::unordered_set<Guid> selected;
        for (Guid entityId : entityIds)
        {
            if (scene.findEntity(entityId) && selected.insert(entityId).second)
                snapshot->selectedIds.push_back(entityId);
        }
        for (Entity* const& ref : scene.getEntities())
        {
            Entity* entity = ref;
            if (!selected.contains(entity->getGuid()))
                continue;
            bool hasSelectedAncestor = false;
            for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
                if (selected.contains(ancestor->getGuid()))
                {
                    hasSelectedAncestor = true;
                    break;
                }
            if (hasSelectedAncestor)
                continue;

            snapshot->rootIds.push_back(entity->getGuid());
            capturePrefabInstantiation(entity, snapshot->subtree);
            for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
            {
                if (PrefabInstance* instance = ancestor->getComponent<PrefabInstance>())
                {
                    DeletedPrefabTracking& tracking = snapshot->prefabTracking.emplace_back();
                    tracking.instanceId = instance->getGuid();
                    capturePrefabSubtree(*instance, entity, tracking.nodes, tracking.overrides);
                    break;
                }
            }
        }

        for (const DeletedPrefabTracking& tracking : snapshot->prefabTracking)
            if (auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(tracking.instanceId)))
                removePrefabSubtree(scene, *instance, tracking.nodes);
        for (Guid entityId : snapshot->selectedIds)
            selection.setSelected(entityId, false);
        for (Guid rootId : snapshot->rootIds)
            if (Entity* root = scene.findEntity(rootId))
                destroySubtree(scene, root);
        for (HString folderName : folderNames)
        {
            if (std::optional<DeletedFolder> deleted = captureAndRemoveFolder(scene, folderName))
                snapshot->folders.push_back(std::move(*deleted));
        }

        if (snapshot->rootIds.empty() && snapshot->folders.empty())
            return;

        undoStack.push("Delete",
            [snapshot, selection = &selection]()
            {
                Scene& scene = *findScene(snapshot->sceneGuid);
                for (auto it = snapshot->folders.rbegin(); it != snapshot->folders.rend(); ++it)
                    restoreDeletedFolder(scene, *it);
                if (!snapshot->subtree.entities.empty() && !restorePrefabInstantiation(scene, snapshot->subtree))
                    return;
                for (const DeletedPrefabTracking& tracking : snapshot->prefabTracking)
                    if (auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(tracking.instanceId)))
                        restorePrefabSubtree(scene, *instance, tracking.nodes, tracking.overrides);
                for (Guid entityId : snapshot->selectedIds)
                    selection->setSelected(entityId, true);
            },
            [snapshot, selection = &selection]()
            {
                Scene& scene = *findScene(snapshot->sceneGuid);
                for (Guid entityId : snapshot->selectedIds)
                    selection->setSelected(entityId, false);
                for (const DeletedPrefabTracking& tracking : snapshot->prefabTracking)
                    if (auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(tracking.instanceId)))
                        removePrefabSubtree(scene, *instance, tracking.nodes);
                for (Guid rootId : snapshot->rootIds)
                    if (Entity* root = scene.findEntity(rootId))
                        destroySubtree(scene, root);
                for (const DeletedFolder& deleted : snapshot->folders)
                    scene.removeFolder(deleted.name);
            });
    }

    void deleteSelectionWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack)
    {
        const auto& selectedIds = selection.getSelectedEntityIds();
        const std::vector<Guid> entityIds(selectedIds.begin(), selectedIds.end());
        const auto selectedFolders = selection.getSelectedFolders();
        const std::vector<HString> folderNames(selectedFolders.begin(), selectedFolders.end());
        deleteWithUndo(scene, selection, undoStack, entityIds, folderNames);
    }

    void setVisibleInEditor(Scene& scene, UndoStack& undoStack, std::span<const Guid> rootIds, bool visible)
    {
        std::unordered_set<Guid> visited;
        std::vector<VisibilityChange> changes;
        for (Guid rootId : rootIds)
        {
            if (Entity* root = scene.findEntity(rootId))
                collectSubtreeVisibilityChanges(root, visible, visited, changes);
        }
        applyVisibilityWithUndo(scene, undoStack, visible ? "Show" : "Hide", std::move(changes), visible);
    }

    void hideSelectionInEditor(Scene& scene, const SceneSelection& selection, UndoStack& undoStack)
    {
        setVisibleInEditor(scene, undoStack, collectSelectedEntityIds(scene, selection), false);
    }

    void showAllInEditor(Scene& scene, UndoStack& undoStack)
    {
        std::vector<VisibilityChange> changes;
        for (Entity* const& entity : scene.getEntities())
        {
            if (!entity->isVisibleInEditor())
                changes.push_back(VisibilityChange{ entity->getGuid(), false });
        }
        applyVisibilityWithUndo(scene, undoStack, "Show All", std::move(changes), true);
    }

    void copySelection(const Scene& scene, const SceneSelection& selection, EntityClipboard& clipboard)
    {
        EntityClipboard copied;

        const std::unordered_set<Guid>& selectedIds = selection.getSelectedEntityIds();
        std::vector<Entity*> roots;
        for (Entity* const& entity : scene.getEntities())
        {
            if (!selectedIds.contains(entity->getGuid()))
                continue;

            bool hasSelectedAncestor = false;
            for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
            {
                if (selectedIds.contains(ancestor->getGuid()))
                {
                    hasSelectedAncestor = true;
                    break;
                }
            }
            if (!hasSelectedAncestor)
                roots.push_back(entity);
        }

        if (!roots.empty())
        {
            copied.lastSelectedRoot = roots.size() - 1;
            for (Entity* ancestor = selection.getLastSelectedEntity(); ancestor; ancestor = ancestor->getParent())
            {
                auto rootIt = std::find(roots.begin(), roots.end(), ancestor);
                if (rootIt != roots.end())
                {
                    copied.lastSelectedRoot = static_cast<size_t>(rootIt - roots.begin());
                    break;
                }
            }

            std::vector<Entity*> originals;
            for (Entity* root : roots)
                collectSubtree(root, originals);

            CopyContext context;
            Copier copier(context);
            for (Entity* original : originals)
                copier.allocate(original, nullptr);
            copier.copy();

            for (Entity* original : originals)
            {
                Entity* copy = static_cast<Entity*>(context.findCopy(original));
                copied.entities.emplace_back(copy);
                copied.entityRoots.push_back(std::make_shared<EntityClipboard::EntityRoot>(copy));
            }

            for (Entity* root : roots)
            {
                Entity* copy = static_cast<Entity*>(context.findCopy(root));
                Entity* parent = root->getParent();
                copied.roots.push_back({ copy, parent ? parent->getGuid() : Guid(), scene.getFolderOfEntity(root) });
                copy->setParent(nullptr, ReparentMode::Keep_World);
            }
        }

        for (HString folderName : selection.getSelectedFolders())
        {
            if (!scene.findFolder(folderName))
                continue;

            bool hasSelectedAncestor = false;
            for (HString ancestor = scene.getParentFolder(folderName); !ancestor.empty(); ancestor = scene.getParentFolder(ancestor))
            {
                if (selection.isFolderSelected(ancestor))
                {
                    hasSelectedAncestor = true;
                    break;
                }
            }
            if (hasSelectedAncestor)
                continue;

            EntityClipboard::FolderRoot& root = copied.folders.emplace_back();
            root.parentName = scene.getParentFolder(folderName);
            collectFolderTree(scene, folderName, root.node);
        }

        if (!copied.empty())
            clipboard = std::move(copied);
    }

    void pasteWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, const EntityClipboard& clipboard, const char* undoName, Entity* defaultParent)
    {
        if (clipboard.empty())
            return;

        auto snapshot = std::make_shared<PasteSnapshot>();
        snapshot->sceneGuid = scene.getGuid();

        {
            for (const EntityClipboard::FolderRoot& root : clipboard.folders)
            {
                const HString parentName = scene.findFolder(root.parentName) ? root.parentName : HString();
                const size_t firstCreated = snapshot->folders.size();
                createFolderTree(scene, root.node, parentName, snapshot->folders);
                if (snapshot->folders.size() > firstCreated)
                    snapshot->rootFolderNames.push_back(snapshot->folders[firstCreated].name);
            }
        }

        if (!clipboard.entities.empty())
        {
            CopyContext context;
            Copier copier(context);
            for (Entity* const& original : clipboard.entities)
                copier.allocate(original, &scene);
            copier.copy();

            std::vector<Entity*> pastedRoots;
            for (const EntityClipboard::Root& root : clipboard.roots)
            {
                Entity* pasted = static_cast<Entity*>(context.findCopy(root.entity));
                Entity* parent = scene.findEntity(root.parentId);
                if (!parent)
                    parent = defaultParent;
                if (parent)
                    pasted->setParent(parent, ReparentMode::Keep_World);
                else if (scene.findFolder(root.folderName))
                    scene.moveEntityToFolder(pasted, root.folderName);
                pastedRoots.push_back(pasted);
            }

            std::vector<Entity*> pastedEntities;
            for (Entity* pastedRoot : pastedRoots)
            {
                snapshot->rootIds.push_back(pastedRoot->getGuid());
                collectSubtree(pastedRoot, pastedEntities);
            }
            if (clipboard.lastSelectedRoot < snapshot->rootIds.size())
            {
                const auto lastIt = snapshot->rootIds.begin() + static_cast<ptrdiff_t>(clipboard.lastSelectedRoot);
                std::rotate(lastIt, lastIt + 1, snapshot->rootIds.end());
            }
            for (auto it = pastedEntities.rbegin(); it != pastedEntities.rend(); ++it)
                snapshot->entityIdsChildrenFirst.push_back((*it)->getGuid());
        }

        selection.clear();
        for (Guid rootId : snapshot->rootIds)
            selection.setSelected(rootId, true);
        for (HString folderName : snapshot->rootFolderNames)
            selection.setFolderSelected(folderName, true);

        undoStack.push(undoName,
            [snapshot, selection = &selection]()
            {
                Scene& scene = *findScene(snapshot->sceneGuid);
                for (Guid rootId : snapshot->rootIds)
                    selection->setSelected(rootId, false);
                for (HString folderName : snapshot->rootFolderNames)
                    selection->setFolderSelected(folderName, false);

                if (!snapshot->entitiesCaptured)
                {
                    for (Guid entityId : snapshot->entityIdsChildrenFirst)
                    {
                        Entity* entity = scene.findEntity(entityId);
                        assert(entity);
                        snapshot->deleted.push_back(captureAndDestroyEntity(scene, entity));
                    }
                    snapshot->entitiesCaptured = true;
                }
                else
                {
                    for (const DeletedEntity& deleted : snapshot->deleted)
                        redoDeleteEntity(scene, deleted);
                }

                for (auto it = snapshot->folders.rbegin(); it != snapshot->folders.rend(); ++it)
                    scene.removeFolder(it->name);
            },
            [snapshot, selection = &selection]()
            {
                Scene& scene = *findScene(snapshot->sceneGuid);
                for (const CreatedFolder& folder : snapshot->folders)
                {
                    scene.createFolder(folder.name, folder.parentName);
                    scene.moveFolder(folder.name, folder.index);
                }
                for (auto it = snapshot->deleted.rbegin(); it != snapshot->deleted.rend(); ++it)
                    restoreDeletedEntity(scene, *it);

                selection->clear();
                for (Guid rootId : snapshot->rootIds)
                    selection->setSelected(rootId, true);
                for (HString folderName : snapshot->rootFolderNames)
                    selection->setFolderSelected(folderName, true);
            });
    }

    void duplicateSelectionWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, Entity* defaultParent)
    {
        EntityClipboard duplicated;
        copySelection(scene, selection, duplicated);
        pasteWithUndo(scene, selection, undoStack, duplicated, "Duplicate", defaultParent);
    }

    void recordObjectEditWithUndo(
        Object& target,
        std::string_view undoName,
        std::span<const HString> propertyNames,
        UndoStack& undoStack,
        const std::function<void()>& editAction)
    {
        std::vector<const Property*> properties;
        properties.reserve(propertyNames.size());
        for (HString propertyName : propertyNames)
        {
            if (const Property* property = target.getClass()->getProperty(propertyName))
                properties.emplace_back(property);
        }

        if (properties.empty())
        {
            editAction();
            return;
        }

        Entity* ownerEntity = nullptr;
        std::function<Object*()> resolveTarget;
        if (target.getClass()->isDerivedFrom(Component::staticClass()))
        {
            auto& component = static_cast<Component&>(target);
            ownerEntity = component.getEntity();
            resolveTarget = [ref = ComponentRef::capture(component)]() -> Object* { return ref.resolve(); };
        }
        else if (target.getClass()->isDerivedFrom(Entity::staticClass()))
        {
            auto& entity = static_cast<Entity&>(target);
            ownerEntity = &entity;
            resolveTarget = [ref = EntityRef::capture(entity)]() -> Object* { return ref.resolve(); };
        }
        else
        {
            editAction();
            return;
        }

        const PropertyValueSet before = PropertyValueSet::capture(properties, &target);
        editAction();
        const PropertyValueSet after = PropertyValueSet::capture(properties, &target);

        auto delta = std::make_shared<const PropertyDelta>(PropertyDelta::between(before, after));
        if (delta->empty())
            return;

        Guid instanceId;
        Guid templateNodeId;
        std::vector<std::pair<HString, bool>> overrides;
        if (ownerEntity && ownerEntity->getScene())
        {
            for (Entity* ancestor = ownerEntity; ancestor; ancestor = ancestor->getParent())
            {
                PrefabInstance* instance = ancestor->getComponent<PrefabInstance>();
                if (!instance)
                    continue;

                if (std::optional<Guid> foundId = instance->findTemplateNodeId(&target))
                {
                    instanceId = instance->getGuid();
                    templateNodeId = *foundId;

                    const auto oldValues = before.values();
                    const auto newValues = after.values();
                    const size_t count = std::min({ properties.size(), oldValues.size(), newValues.size() });
                    for (size_t i = 0; i < count; ++i)
                    {
                        if (oldValues[i] == newValues[i])
                            continue;
                        HString propertyName = properties[i]->getName();
                        overrides.emplace_back(propertyName, instance->isOverridden(templateNodeId, propertyName));
                        instance->addOverride(templateNodeId, propertyName);
                    }
                }
                break;
            }
        }

        auto applyDelta = [resolveTarget, delta, instanceId, templateNodeId, overrides](bool forward)
        {
            Object* resolved = resolveTarget();
            if (!resolved)
                return;

            delta->apply(resolved, forward);
            if (!instanceId.isValid() || overrides.empty())
                return;

            auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
            if (!instance || instance->resolveNode(templateNodeId) != resolved)
                return;

            for (const auto& [propertyName, wasOverridden] : overrides)
            {
                if (forward || wasOverridden)
                    instance->addOverride(templateNodeId, propertyName);
                else
                    instance->removeOverride(templateNodeId, propertyName);
            }
        };

        undoStack.push(undoName, [applyDelta]() { applyDelta(false); }, [applyDelta]() { applyDelta(true); });
    }

    void recordObjectEditWithUndo(
        Object& target,
        std::string_view undoName,
        HString propertyName,
        UndoStack& undoStack,
        const std::function<void()>& editAction)
    {
        const HString names[] = { propertyName };
        recordObjectEditWithUndo(target, undoName, names, undoStack, editAction);
    }
}
