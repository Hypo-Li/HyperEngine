#include "SceneView.h"
#include "EntityCreation.h"
#include "SceneEditActions.h"
#include "../ComponentRef.h"
#include "../ShortcutTable.h"
#include "../EntityBounds.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Component/Collider/MeshCollider.h>
#include <Engine/Component/Renderer/GlobeRenderer.h>
#include <Engine/Component/Renderer/MeshRenderer.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>
#include <Engine/Component/Renderer/SplineMeshRenderer.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Component/Prefab/PrefabInstance.h>
#include <Engine/Context.h>
#include <Engine/Framework/Component.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Prefab.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Material/Material.h>
#include <Engine/Mesh/SkeletalMesh.h>
#include <Engine/Mesh/StaticMesh.h>

#include <Renderer/HitTest.h>

#include <HypImGui/IconsMaterialSymbols.h>

#include <imgui.h>

namespace hyp::ed
{
    namespace
    {
        constexpr double kDropFallbackDistance = 5.0;

        Mesh* getRendererMesh(MeshRenderer& renderer)
        {
            Class* clazz = renderer.getClass();
            if (clazz->isDerivedFrom(StaticMeshRenderer::staticClass()))
                return static_cast<StaticMeshRenderer&>(renderer).getMesh();
            if (clazz->isDerivedFrom(SkeletalMeshRenderer::staticClass()))
                return static_cast<SkeletalMeshRenderer&>(renderer).getMesh();
            if (clazz->isDerivedFrom(SplineMeshRenderer::staticClass()))
                return static_cast<SplineMeshRenderer&>(renderer).getMesh();
            return nullptr;
        }

        Entity* findEnclosingPrefabRoot(Entity* entity)
        {
            for (Entity* current = entity; current; current = current->getParent())
            {
                if (current->getComponent<PrefabInstance>())
                    return current;
            }
            return nullptr;
        }
    }

    SceneView::SceneView(Scene* scene, SceneSelection& selection, UndoStack& undoStack, ShortcutTable& shortcuts, std::string windowId, HString renderTargetName) :
        EditorWindow("SceneView", std::move(windowId)),
        mScene(scene),
        mSelection(selection),
        mUndoStack(undoStack),
        mShortcuts(shortcuts),
        mViewport(renderTargetName)
    {
        setIcon(ICON_MS_VIEW_IN_AR);
        setWindowPadding(ImVec2(0.0f, 0.0f));

        // 点中什么、要不要选中完全是这个窗口自己的事——SceneViewport 本身不知道 SceneSelection
        // 存在, 见 PickResult 的注释
        mViewport.setPickCallback(
            [this](PickResult result)
            {
                const bool additive = result.shift || result.ctrl;
                if (result.component)
                {
                    Entity* clicked = result.component->getEntity();
                    Entity* selected = clicked;
                    if (!additive)
                    {
                        if (Entity* prefabRoot = findEnclosingPrefabRoot(clicked))
                        {
                            bool containsPrefabSelection = false;
                            for (Guid id : mSelection.getSelectedEntityIds())
                            {
                                Entity* entity = mScene ? mScene->findEntity(id) : nullptr;
                                if (findEnclosingPrefabRoot(entity) == prefabRoot)
                                {
                                    containsPrefabSelection = true;
                                    break;
                                }
                            }
                            if (!containsPrefabSelection)
                                selected = prefabRoot;
                        }
                    }
                    const Guid entityId = selected->getGuid();
                    if (additive)
                        mSelection.setSelected(entityId, !mSelection.isSelected(entityId));
                    else
                        mSelection.selectOnly(entityId);
                    if (mSelection.isSelected(entityId) && mSelectionCallback)
                        mSelectionCallback(entityId);
                }
                else if (!additive)
                {
                    mSelection.clear();
                }
            }
        );

        mViewport.setAssetDropHandler({
            [this](Class* rootClass)
            {
                Scene* scene = mScene;
                if (!scene || scene->getPlayState() != PlayState::Stopped)
                    return false;
                return rootClass
                    && (rootClass->isDerivedFrom(StaticMesh::staticClass())
                        || rootClass->isDerivedFrom(SkeletalMesh::staticClass())
                        || (mAllowPrefabDrop && rootClass->isDerivedFrom(Prefab::staticClass()))
                        || rootClass->isDerivedFrom(Material::staticClass())
                        || rootClass->isDerivedFrom(Animation::staticClass()));
            },
            [this](Guid asset, Class* rootClass, PickResult pick) { onAssetDropped(asset, rootClass, pick); }
        });

        mViewport.setGizmoDragCallbacks({
            [this](GizmoMode mode, const GeoCoordSystem* globe)
            {
                Scene* scene = mScene;
                return scene && mGizmoTarget.begin(*scene, mSelection, mode, globe);
            },
            [this](const GizmoDelta& delta) { mGizmoTarget.apply(delta); },
            [this]() { mGizmoTarget.end(mUndoStack); },
            [this]() { mGizmoTarget.cancel(); }
        });
    }

    SceneView::~SceneView()
    {
    }

    void SceneView::setScene(Scene* scene) noexcept
    {
        if (mScene == scene)
            return;
        mViewport.detachCamera();
        mViewport.clearGizmo();
        mScene = scene;
    }

    void SceneView::focusEntity(Guid entityId)
    {
        Scene* scene = mScene;
        if (!scene || scene->getPlayState() != PlayState::Stopped)
            return;

        Entity* entity = scene->findEntity(entityId);
        if (!entity)
            return;

        mViewport.focusBounds(computeEntityBoundingSphere(*entity, true));
    }

    void SceneView::onVisibilityChanged()
    {
        if (!isVisible())
            mViewport.detachCamera();
    }

    void SceneView::onAssetDropped(Guid guid, Class* rootClass, const PickResult& pick)
    {
        Scene* scene = mScene;
        if (!scene || scene->getPlayState() != PlayState::Stopped)
            return;

        requestFocus();

        Asset* asset = Context::get().getAssetManager().getAsset(guid);
        if (!asset)
            return;

        if (rootClass->isDerivedFrom(Material::staticClass()))
        {
            assignDroppedMaterial(*asset, pick);
            return;
        }

        if (rootClass->isDerivedFrom(Animation::staticClass()))
        {
            assignDroppedAnimation(*asset, pick);
            return;
        }

        Entity* defaultParent = scene->findEntity(mDefaultParentId);

        const double3 position = pick.worldPosition
            ? *pick.worldPosition
            : pick.rayOrigin + double3(pick.rayDirection) * kDropFallbackDistance;

        if (mAllowPrefabDrop && rootClass->isDerivedFrom(Prefab::staticClass()))
        {
            Prefab* prefab = asset->getOrLoadRootObject<Prefab>();
            Entity* root = prefab ? instantiatePrefabWithUndo(*scene, mSelection, mUndoStack, *prefab, position) : nullptr;
            if (!root)
                return;
            if (!asset->getName().empty())
                root->setName(asset->getName());
        }
        else if (rootClass->isDerivedFrom(StaticMesh::staticClass()))
        {
            StaticMesh* mesh = asset->getOrLoadRootObject<StaticMesh>();
            createEntityWithUndo(*scene, mSelection, mUndoStack, asset->getName(), [&](Entity& entity)
            {
                if (defaultParent)
                    entity.setParent(defaultParent, ReparentMode::Keep_Local);
                entity.getTransform().setWorldPosition(position);
                entity.addComponent<StaticMeshRenderer>()->setMesh(mesh);
            });
        }
        else if (rootClass->isDerivedFrom(SkeletalMesh::staticClass()))
        {
            SkeletalMesh* mesh = asset->getOrLoadRootObject<SkeletalMesh>();
            createEntityWithUndo(*scene, mSelection, mUndoStack, asset->getName(), [&](Entity& entity)
            {
                if (defaultParent)
                    entity.setParent(defaultParent, ReparentMode::Keep_Local);
                entity.getTransform().setWorldPosition(position);
                entity.addComponent<SkeletalMeshRenderer>()->setMesh(mesh);
            });
        }

        if (Entity* created = mSelection.getSingleSelectedEntity(); created && mSelectionCallback)
            mSelectionCallback(created->getGuid());
    }

    void SceneView::assignDroppedMaterial(Asset& materialAsset, const PickResult& pick)
    {
        if (pick.component && pick.component->getClass()->isDerivedFrom(GlobeRenderer::staticClass()))
        {
            GlobeRenderer& globe = *static_cast<GlobeRenderer*>(pick.component);
            Material* after = materialAsset.getOrLoadRootObject<Material>();
            if (!after || globe.getMaterial() == after)
                return;

            recordObjectEditWithUndo(globe, "Assign Material", "Material"_hs, mUndoStack, [&]()
            {
                globe.setMaterial(after);
            });
            return;
        }

        if (!pick.component || !pick.component->getClass()->isDerivedFrom(MeshRenderer::staticClass()))
            return;

        MeshRenderer& renderer = *static_cast<MeshRenderer*>(pick.component);
        Mesh* mesh = getRendererMesh(renderer);
        if (!mesh)
            return;

        const uint32_t lodLevel = getMeshSubIndexLod(pick.subIndex);
        const uint32_t submeshIndex = getMeshSubIndexSubmesh(pick.subIndex);
        if (lodLevel >= mesh->getLODCount() || submeshIndex >= mesh->getLOD(lodLevel).sections.size())
            return;

        const uint32_t slot = mesh->getLOD(lodLevel).sections[submeshIndex].materialIndex;
        if (slot >= renderer.getOverrideMaterialCount())
            return;

        Material* after = materialAsset.getOrLoadRootObject<Material>();
        if (!after || renderer.getOverrideMaterial(slot) == after)
            return;

        recordObjectEditWithUndo(renderer, "Assign Material", "Override Materials"_hs, mUndoStack, [&]()
        {
            renderer.setOverrideMaterial(slot, after);
        });
    }

    void SceneView::assignDroppedAnimation(Asset& animationAsset, const PickResult& pick)
    {
        if (!pick.component || !pick.component->getClass()->isDerivedFrom(SkeletalMeshRenderer::staticClass()))
            return;

        SkeletalMeshRenderer& renderer = *static_cast<SkeletalMeshRenderer*>(pick.component);
        Animation* after = animationAsset.getOrLoadRootObject<Animation>();
        if (!after || renderer.getAnimation() == after)
            return;

        recordObjectEditWithUndo(renderer, "Assign Animation", "Animation"_hs, mUndoStack, [&]()
        {
            renderer.setAnimation(after);
        });
    }

    void SceneView::onDraw()
    {
        ImVec2 availSize = ImGui::GetContentRegionAvail();
        if (availSize.x <= 0.0f || availSize.y <= 0.0f)
            return;

        Scene* scene = mScene;
        const bool editing = scene && scene->getPlayState() == PlayState::Stopped;
        mViewport.setVisualizationActive(editing);

        std::unordered_set<Guid> outlineOwners;
        std::unordered_set<Guid> visitedEntities;
        if (editing)
        {
            std::vector<Entity*> pending;
            for (Guid id : mSelection.getSelectedEntityIds())
                if (Entity* entity = scene->findEntity(id))
                    pending.push_back(entity);
            while (!pending.empty())
            {
                Entity* entity = pending.back();
                pending.pop_back();
                if (!visitedEntities.insert(entity->getGuid()).second)
                    continue;
                for (const auto& component : entity->getAllComponents())
                    outlineOwners.insert(component->getGuid());
                for (size_t i = 0; i < entity->getChildCount(); ++i)
                    pending.push_back(entity->getChild(i));
            }
        }
        mViewport.setOutlineOwners(std::move(outlineOwners));

        Entity* selectedEntity = mSelection.getLastSelectedEntity();
        if (editing && selectedEntity)
        {
            const Transform& transform = selectedEntity->getTransform();
            mViewport.setGizmoTransform(transform.getWorldPosition(), transform.getWorldRotation());
        }
        else
        {
            mViewport.clearGizmo();
        }

        const bool clearSelectionRequested = !mViewport.isGizmoDragActive() && ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);

        mShortcuts.update();

        mViewport.draw(scene, availSize, ImGui::GetIO().DeltaTime);

        if (clearSelectionRequested)
            mSelection.clear();
    }
}
