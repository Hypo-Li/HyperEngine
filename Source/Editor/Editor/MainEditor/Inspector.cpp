#include "Inspector.h"
#include "AssetBrowser.h"
#include "../ComponentRef.h"
#include "../Panel/ComponentPanelRegistry.h"
#include "../Panel/TransformPanel.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Reflection/Class.h>
#include <Core/Serialization/BinaryLoader.h>
#include <Core/Serialization/BinarySaver.h>
#include <Core/Serialization/SerializeContext.h>
#include <Core/Serialization/Serializer.h>
#include <Engine/Context.h>
#include <Engine/Component/Prefab/PrefabInstance.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>

#include <HypImGui/IconsMaterialSymbols.h>
#include <HypImGui/ImGuiFilterableCombo.h>
#include <HypImGui/ImGuiEnumWidgets.h>
#include <HypImGui/ImGuiPropertyWidgets.h>

#include <imgui.h>

#include <functional>
#include <algorithm>
#include <string>

namespace hyp::ed
{
    namespace
    {
        PrefabInstance* findTrackedPrefabInstance(Entity& entity)
        {
            for (Entity* ancestor = &entity; ancestor; ancestor = ancestor->getParent())
            {
                PrefabInstance* instance = ancestor->getComponent<PrefabInstance>();
                if (instance && instance->findTemplateNodeId(&entity))
                    return instance;
            }
            return nullptr;
        }

        struct PrefabOverrideTracker
        {
            Guid instanceId;
            std::optional<Guid> templateId;
            HString propertyName;
            bool wasOverridden = false;

            void set(bool overridden) const
            {
                if (!templateId || !instanceId.isValid())
                    return;
                auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
                if (!instance || !instance->resolveNode(*templateId))
                    return;
                if (overridden)
                    instance->addOverride(*templateId, propertyName);
                else
                    instance->removeOverride(*templateId, propertyName);
            }
        };

        PrefabOverrideTracker makePrefabOverrideTracker(Entity& entity, HString propertyName)
        {
            PrefabOverrideTracker tracker;
            tracker.propertyName = propertyName;
            if (PrefabInstance* instance = findTrackedPrefabInstance(entity))
            {
                tracker.instanceId = instance->getGuid();
                tracker.templateId = instance->findTemplateNodeId(&entity);
                tracker.wasOverridden = tracker.templateId && instance->isOverridden(*tracker.templateId, propertyName);
            }
            return tracker;
        }

        bool drawComponentClassCombo(Class** selected)
        {
            static const std::vector<Class*> classes = []
            {
                std::vector<Class*> result;
                std::function<void(Class*)> collect = [&](Class* type)
                {
                    if (!type->isAbstract() && !type->isDerivedFrom(PrefabInstance::staticClass()))
                        result.emplace_back(type);
                    for (Class* child : type->getDerivedClasses())
                        collect(child);
                };
                collect(Component::staticClass());
                std::sort(result.begin(), result.end(), [](Class* a, Class* b)
                {
                    return a->getName().toStringView() < b->getName().toStringView();
                });
                return result;
            }();
            bool changed = false;
            const char* preview = *selected ? (*selected)->getDisplayName().toCString() : "(None)";
            if (BeginFilterableCombo("##AddComponentType", preview))
            {
                for (Class* type : classes)
                {
                    if (FilterableComboItem(type->getDisplayName().toCString(), type == *selected))
                    {
                        *selected = type;
                        changed = true;
                    }
                }
                EndFilterableCombo();
            }
            return changed;
        }

        // Add/Remove Component 共用的快照: 序列化出的组件数据 + 足够重新定位它属于哪个
        // Entity 的身份信息(ComponentRef)。undo/redo 的闭包要活到很久以后才可能被调用,
        // 这期间对应的 Component、甚至 Entity 完全可能已经被删除、又被 undo 恢复成新地址的
        // 对象——所以只捕获这份快照 + ComponentRef, 不捕获 Component&/Entity*, 真正要用的
        // 时候现查一遍(见 attachComponentFromSnapshot()/detachComponentByRef())。
        struct ComponentSnapshot
        {
            ComponentRef ref;
            size_t componentIndex;
            std::vector<uint8_t> bodyData;
            std::vector<AssetImportEntry> importEntries;
            std::vector<AssetExportEntry> exportEntries;
            std::vector<uint8_t> bulkSection;
        };

        ComponentSnapshot captureComponentSnapshot(Component& component)
        {
            ComponentRef ref = ComponentRef::capture(component);

            // rootGuid 传 component 自己的 Guid: 它自己会被归到 export(身体正常写进去); 它的
            // owner(Entity)不是它那棵树的一部分, 会被归到 import——不是真正的 Asset, 不查
            // AssetManager, 直接把活的 Entity 喂给 registerKnownObject()。其它引用(Mesh/
            // Material 这类)才是真正的外部 Asset, 交给 AssetManager 解析(见
            // attachComponentFromSnapshot())。
            SerializeContext saveContext(false, ref.componentGuid);
            BinarySaver saver;
            Serializer saveSerializer(saver, saveContext);
            Object* rootObject = &component;
            saveSerializer.serializeObject(rootObject);

            return ComponentSnapshot{
                ref,
                component.getEntity()->getComponentIndex(&component),
                saver.pack(),
                saveContext.getImportEntries(),
                saveContext.getExportEntries(),
                saveContext.getBulkSection(),
            };
        }

        // 把快照重新变成一个真正的 Component 对象, 挂回它当初所属的 Entity——Guid、属性都
        // 跟捕获快照那一刻完全一致(不管是 Remove 的 undo 还是 Add 的 redo, 都是"重新变出
        // 跟原来一模一样的那个组件"这同一件事)。
        void attachComponentFromSnapshot(const ComponentSnapshot& snapshot)
        {
            Entity* entity = snapshot.ref.resolveEntity();
            if (Scene* scene = entity->getScene())
                scene->flushPendingDestroy();

            AssetManager& assetManager = Context::get().getAssetManager();
            SerializeContext loadContext(true, snapshot.ref.componentGuid);
            loadContext.setImportEntries(snapshot.importEntries);
            loadContext.setExportEntries(snapshot.exportEntries);
            loadContext.setBulkSection(snapshot.bulkSection);
            for (const AssetImportEntry& importEntry : snapshot.importEntries)
            {
                if (importEntry.guid == snapshot.ref.entityRef.entityGuid)
                {
                    loadContext.registerKnownObject(importEntry.guid, entity);
                    continue;
                }
                // 这个引用指向的资产可能在组件被删除之后又被删掉了(资产删除现在还没有
                // 自己的 undo 记录)——查不到就注册一个 nullptr, 让这个引用退化成空引用,
                // 跟 Mesh/Material combo 本来就允许留空是同一个语义, 不能假设它一定还在、
                // 断言崩掉。
                Asset* asset = assetManager.getAsset(importEntry.guid);
                if (!asset)
                    LOG_WARN("Component undo/redo: referenced asset {} no longer exists, reference will be empty", importEntry.guid.toString());
                loadContext.registerKnownObject(importEntry.guid, asset ? asset->getOrLoadRootObject() : nullptr);
            }

            BinaryLoader loader;
            loader.unpack(snapshot.bodyData);
            Serializer loadSerializer(loader, loadContext);
            Object* restoredObject = nullptr;
            loadSerializer.serializeObject(restoredObject);
            Component* restoredComponent = static_cast<Component*>(restoredObject);
            entity->attachComponent(restoredComponent);
            entity->moveComponent(restoredComponent, snapshot.componentIndex);
        }

        // 按 ref 现查一遍活的 Component 再删——不能对着 undo/redo 恢复出来的新地址对象留
        // 一份旧指针。
        void detachComponentByRef(const ComponentRef& ref)
        {
            Component* component = ref.resolve();
            component->getEntity()->removeComponent(component);
        }
    }

    Inspector::Inspector(SceneSelection& selection, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser, std::string windowId) :
        EditorWindow("Inspector", std::move(windowId)),
        mSelection(selection),
        mUndoStack(undoStack),
        mIconProvider(iconProvider),
        mAssetBrowser(assetBrowser)
    {
        setIcon(ICON_MS_TUNE);
    }

    PrefabInstance* Inspector::findPrefabInstance(Entity& entity)
    {
        Scene* scene = entity.getScene();
        if (!scene)
            return nullptr;
        const uint32_t sceneVersion = scene->getChangeVersion();
        const uint32_t transformVersion = entity.getTransform().getChangeVersion();
        const uint64_t undoRevision = mUndoStack.getRevision();
        if (!mPrefabCacheValid || mPrefabCacheScene != scene->getGuid() ||
            mPrefabCacheEntity != entity.getGuid() || mPrefabCacheSceneVersion != sceneVersion ||
            mPrefabCacheTransformVersion != transformVersion || mPrefabCacheUndoRevision != undoRevision)
        {
            mPrefabCacheScene = scene->getGuid();
            mPrefabCacheEntity = entity.getGuid();
            mPrefabCacheSceneVersion = sceneVersion;
            mPrefabCacheTransformVersion = transformVersion;
            mPrefabCacheUndoRevision = undoRevision;
            mPrefabCacheInstance = Guid();
            for (Entity* ancestor = &entity; ancestor; ancestor = ancestor->getParent())
            {
                PrefabInstance* instance = ancestor->getComponent<PrefabInstance>();
                if (!instance)
                    continue;
                if (instance->findTemplateNodeId(&entity) || instance->isNodeAdded(&entity))
                    mPrefabCacheInstance = instance->getGuid();
                break;
            }
            mPrefabCacheValid = true;
        }
        if (!mPrefabCacheInstance.isValid())
            return nullptr;
        auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(mPrefabCacheInstance));
        if (!instance)
            mPrefabCacheValid = false;
        return instance;
    }

    void Inspector::onDraw()
    {
        size_t selectedCount = mSelection.getSelectedCount();
        Entity* entity = selectedCount == 1 ? mSelection.getSingleSelectedEntity() : nullptr;
        if (!entity)
        {
            mPrefabCacheValid = false;
            mComponentPanels.clear();
            mTransformPanel.reset();
            mSelectedAddComponentClass = nullptr;
            if (selectedCount > 1)
                ImGui::Text("%zu Entities Selected", selectedCount);
            else
                ImGui::TextDisabled("No Entity Selected");
            return;
        }

        if (PrefabInstance* instance = findPrefabInstance(*entity))
        {
            Prefab* prefab = instance->getSourcePrefab();
            Asset* asset = prefab ? Context::get().getAssetManager().getAsset(prefab->getGuid()) : nullptr;
            const char* name = asset ? asset->getName().toCString() : "(unsaved prefab)";
            ImGui::Text("Prefab: %s", name);
            ImGui::SameLine();
            const size_t differenceCount = instance->getOverrides().size() +
                instance->getAddedNodes().size() + instance->getRemovedNodes().size();
            const std::string overrideLabel = "Overrides (" + std::to_string(differenceCount) + ")##PrefabOverrides";
            if (ImGui::Button(overrideLabel.c_str()))
                ImGui::OpenPopup("PrefabOverrides");
            if (ImGui::BeginPopup("PrefabOverrides"))
            {
                ImGui::Text("Properties: %zu", instance->getOverrides().size());
                ImGui::Text("Added: %zu", instance->getAddedNodes().size());
                ImGui::Text("Removed: %zu", instance->getRemovedNodes().size());
                for (const auto& entry : instance->getOverrides())
                    ImGui::Text("%s: %s", entry.templateNodeId.toString().c_str(), entry.propertyName.toCString());
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Revert All"))
            {
                mPrefabActionFailed = !instance->revertAllOverrides();
                mPrefabCacheValid = false;
                return;
            }
            ImGui::SameLine();
            if (ImGui::Button("Apply All"))
            {
                mPrefabActionFailed = !instance->applyToPrefab();
                if (mPrefabActionFailed)
                    LOG_WARN("Failed to apply Prefab instance");
                mPrefabCacheValid = false;
                return;
            }
            if (mPrefabActionFailed)
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "Prefab operation failed");
        }
        else
            mPrefabActionFailed = false;

        ImGui::SeparatorText("Entity");
        if (BeginPropertyTable("EntityProperties", ImGuiTableFlags_BordersInnerH))
        {
            BeginPropertyRow("Name");
            std::string_view name = entity->getName().toStringView();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(name.data(), name.data() + name.size());

            // Static 的 Entity 不能挂在 Dynamic 的父节点下面(Hierarchy 拖拽也遵守同一条规则),
            // 所以下拉里不提供会破坏这条规则的取值。
            BeginPropertyRow("Mobility");
            Mobility mobility = entity->getMobility();
            const Mobility mobilityBefore = mobility;
            const std::function<bool(Mobility)> isMobilityEnabled = [entity](Mobility value)
            {
                if (value == Mobility::Static)
                {
                    const Entity* parent = entity->getParent();
                    return !parent || parent->getMobility() != Mobility::Dynamic;
                }
                for (size_t i = 0; i < entity->getChildCount(); ++i)
                {
                    if (entity->getChild(i)->getMobility() == Mobility::Static)
                        return false;
                }
                return true;
            };
            if (EnumCombo<Mobility>("##Mobility", &mobility, isMobilityEnabled))
            {
                auto applyMobility = [ref = EntityRef::capture(*entity)](Mobility value) { ref.resolve()->setMobility(value); };
                PrefabOverrideTracker overrideTracker = makePrefabOverrideTracker(*entity, "Mobility"_hs);
                applyMobility(mobility);
                overrideTracker.set(true);
                mUndoStack.push("Change Mobility",
                    [applyMobility, mobilityBefore, overrideTracker]() { applyMobility(mobilityBefore); overrideTracker.set(overrideTracker.wasOverridden); },
                    [applyMobility, mobility, overrideTracker]() { applyMobility(mobility); overrideTracker.set(true); });
            }

            BeginPropertyRow("Visible");
            bool visible = entity->isVisible();
            const bool visibleBefore = visible;
            if (ImGui::Checkbox("##Visible", &visible))
            {
                auto applyVisible = [ref = EntityRef::capture(*entity)](bool value) { ref.resolve()->setVisible(value); };
                PrefabOverrideTracker overrideTracker = makePrefabOverrideTracker(*entity, "Visible"_hs);
                applyVisible(visible);
                overrideTracker.set(true);
                mUndoStack.push("Change Visible",
                    [applyVisible, visibleBefore, overrideTracker]() { applyVisible(visibleBefore); overrideTracker.set(overrideTracker.wasOverridden); },
                    [applyVisible, visible, overrideTracker]() { applyVisible(visible); overrideTracker.set(true); });
            }
            EndPropertyTable();
        }

        ImGui::Spacing();

        Transform& transform = entity->getTransform();
        if (!mTransformPanel || &transform != &mTransformPanel->getTransform())
        {
            mTransformPanel = std::make_unique<TransformPanel>(transform, mTransformSpace, mScaleLocked, mUndoStack, *this);
        }
        mTransformPanel->draw();

        refreshComponentPanels(*entity);

        Component* componentToRemove = nullptr;
        IComponentPanel* reorderedPanel = nullptr;
        for (auto& panel : mComponentPanels)
        {
            const InspectorPanelAction action = panel->draw();
            if (action == InspectorPanelAction::Remove)
                componentToRemove = &panel->getComponent();
            else if (action == InspectorPanelAction::Reorder)
                reorderedPanel = panel.get();
        }

        // Removing after drawing avoids invalidating the component span mid-iteration.
        // mComponentPanels 本身会在下一帧 refreshComponentPanels() 里发现列表变短、自动重建。
        if (componentToRemove)
        {
            removeComponentWithUndo(*entity, componentToRemove);
        }
        else if (reorderedPanel)
        {
            const PanelReorderRequest request = reorderedPanel->takeReorderRequest();
            for (Component* const& component : entity->getAllComponents())
            {
                if (component->getGuid() == request.draggedGuid)
                {
                    moveComponentWithUndo(*component, reorderedPanel->getComponent(), request.insertAfter);
                    break;
                }
            }
        }

        ImGui::Spacing();

        float buttonWidth = ImGui::CalcTextSize("Add Component").x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - buttonWidth);
        drawComponentClassCombo(&mSelectedAddComponentClass);

        ImGui::SameLine();
        ImGui::BeginDisabled(mSelectedAddComponentClass == nullptr);
        if (ImGui::Button("Add Component"))
        {
            addComponentWithUndo(*entity, mSelectedAddComponentClass);
            mSelectedAddComponentClass = nullptr;
        }
        ImGui::EndDisabled();
    }

    void Inspector::removeComponentWithUndo(Entity& entity, Component* component)
    {
        ComponentSnapshot snapshot = captureComponentSnapshot(*component);
        PrefabInstance* instance = findTrackedPrefabInstance(entity);
        std::optional<ComponentRef> instanceRef;
        std::optional<Guid> templateId;
        bool wasAdded = false;
        std::vector<PrefabInstance::Override> overrides;
        if (instance)
        {
            instanceRef = ComponentRef::capture(*instance);
            templateId = instance->findTemplateNodeId(component);
            wasAdded = instance->isNodeAdded(component);
            if (templateId)
            {
                for (const auto& entry : instance->getOverrides())
                    if (entry.templateNodeId == *templateId)
                        overrides.emplace_back(entry);
                instance->removeNode(*templateId);
            }
            if (wasAdded)
                instance->unmarkNodeAdded(component);
        }
        entity.removeComponent(component);

        mUndoStack.push("Remove Component",
            [snapshot, instanceRef, templateId, wasAdded, overrides]()
            {
                attachComponentFromSnapshot(snapshot);
                if (!instanceRef)
                    return;
                PrefabInstance* instance = instanceRef->resolveAs<PrefabInstance>();
                Component* restored = snapshot.ref.resolve();
                if (!instance || !restored)
                    return;
                if (templateId)
                {
                    instance->mapNode(*templateId, restored);
                    for (const auto& entry : overrides)
                        instance->addOverride(entry.templateNodeId, entry.propertyName);
                }
                if (wasAdded)
                    instance->markNodeAdded(restored);
            },
            [ref = snapshot.ref, instanceRef, templateId, wasAdded]()
            {
                Component* component = ref.resolve();
                if (!component)
                    return;
                PrefabInstance* instance = instanceRef ? instanceRef->resolveAs<PrefabInstance>() : nullptr;
                if (instance && templateId)
                    instance->removeNode(*templateId);
                if (instance && wasAdded)
                    instance->unmarkNodeAdded(component);
                detachComponentByRef(ref);
            });
    }

    void Inspector::addComponentWithUndo(Entity& entity, Class* componentClass)
    {
        if (!componentClass || componentClass->isDerivedFrom(PrefabInstance::staticClass()))
            return;
        Component* component = entity.addComponent(componentClass);
        PrefabInstance* instance = findTrackedPrefabInstance(entity);
        std::optional<ComponentRef> instanceRef;
        if (instance && instance->markNodeAdded(component))
            instanceRef = ComponentRef::capture(*instance);
        ComponentSnapshot snapshot = captureComponentSnapshot(*component);

        mUndoStack.push("Add Component",
            [ref = snapshot.ref, instanceRef]()
            {
                Component* component = ref.resolve();
                PrefabInstance* instance = instanceRef ? instanceRef->resolveAs<PrefabInstance>() : nullptr;
                if (instance && component)
                    instance->unmarkNodeAdded(component);
                if (component)
                    detachComponentByRef(ref);
            },
            [snapshot, instanceRef]()
            {
                attachComponentFromSnapshot(snapshot);
                PrefabInstance* instance = instanceRef ? instanceRef->resolveAs<PrefabInstance>() : nullptr;
                Component* component = snapshot.ref.resolve();
                if (instance && component)
                    instance->markNodeAdded(component);
            });
    }

    void Inspector::moveComponentWithUndo(Component& dragged, Component& target, bool insertAfter)
    {
        Entity& entity = *dragged.getEntity();
        const size_t oldIndex = entity.getComponentIndex(&dragged);
        size_t newIndex = entity.getComponentIndex(&target) + (insertAfter ? 1 : 0);
        // moveComponent 的 index 是摘掉自己之后的最终位置
        if (oldIndex < newIndex)
            --newIndex;
        if (newIndex == oldIndex)
            return;

        entity.moveComponent(&dragged, newIndex);

        ComponentRef ref = ComponentRef::capture(dragged);
        mUndoStack.push("Move Component",
            [ref, oldIndex]() { ref.resolveEntity()->moveComponent(ref.resolve(), oldIndex); },
            [ref, newIndex]() { ref.resolveEntity()->moveComponent(ref.resolve(), newIndex); });
    }

    void Inspector::refreshComponentPanels(Entity& entity)
    {
        std::vector<Component*> liveComponents;
        for (Component* const& component : entity.getAllComponents())
        {
            if (!component->getClass()->isDerivedFrom(PrefabInstance::staticClass()))
                liveComponents.emplace_back(component);
        }

        bool stillValid = liveComponents.size() == mComponentPanels.size();
        if (stillValid)
        {
            for (size_t i = 0; i < liveComponents.size(); ++i)
            {
                if (liveComponents[i] != &mComponentPanels[i]->getComponent())
                {
                    stillValid = false;
                    break;
                }
            }
        }
        if (stillValid)
            return;

        mComponentPanels.clear();
        mComponentPanels.reserve(liveComponents.size());
        for (Component* component : liveComponents)
        {
            mComponentPanels.push_back(ComponentPanelRegistry::get().createPanel(*component, mUndoStack, mIconProvider, mAssetBrowser));
            mComponentPanels.back()->setReorderEnabled(true);
        }
    }
}
