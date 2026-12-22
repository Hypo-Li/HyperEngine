#include "PrefabEditorTab.h"

#include "../AssetEditorRegistry.h"
#include "../MainEditor/Hierarchy.h"
#include "../MainEditor/Inspector.h"
#include "../MainEditor/SceneView.h"

#include <Core/Asset/Asset.h>
#include <Core/Serialization/CopyContext.h>
#include <Core/Serialization/Copier.h>

#include <imgui_internal.h>

namespace hyp::ed
{
    namespace
    {
        AssetEditorRegistrar<Prefab, PrefabEditorTab> gRegistrar;
    }

    PrefabEditorTab::PrefabEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorTab(asset),
        mPrefab(asset.getOrLoadRootObject<Prefab>())
    {
        const std::string id = asset.getRootGuid().toString();
        mHierarchy = std::make_unique<Hierarchy>(nullptr, mSelection, sharedUndoStack(), mShortcuts, mClipboard,
            "Prefab.Hierarchy." + id);
        const std::string renderTargetName = "Prefab.Viewport." + id;
        mSceneView = std::make_unique<SceneView>(nullptr, mSelection, sharedUndoStack(), mShortcuts,
            "Prefab.SceneView." + id, HString(std::string_view(renderTargetName)));
        mSceneView->setAllowPrefabDrop(false);
        mInspector = std::make_unique<Inspector>(mSelection, sharedUndoStack(), iconProvider, assetBrowser,
            "Prefab.Inspector." + id);
        mHierarchy->setFocusCallback([this](Guid id) { mSceneView->focusEntity(id); });
        mSceneView->setSelectionCallback([this](Guid id) { mHierarchy->scrollToEntity(id); });

        mShortcuts.bind(kShortcutDelete, ImGuiKey_Delete, [this]
        {
            std::vector<Guid> ids;
            for (Guid id : mSelection.getSelectedEntityIds())
                if (id != mEditRootId)
                    ids.emplace_back(id);
            if (mEditScene)
                deleteWithUndo(*mEditScene, mSelection, sharedUndoStack(), ids);
        });
        mShortcuts.bind("Hide", ImGuiKey_H, [this]
        {
            if (mEditScene) hideSelectionInEditor(*mEditScene, mSelection, sharedUndoStack());
        });
        mShortcuts.bind("ShowAll", ImGuiMod_Alt | ImGuiKey_H, [this]
        {
            if (mEditScene) showAllInEditor(*mEditScene, sharedUndoStack());
        });
        mShortcuts.bind(kShortcutCopy, ImGuiMod_Ctrl | ImGuiKey_C, [this]
        {
            if (mEditScene) copySelection(*mEditScene, mSelection, mClipboard);
        });
        mShortcuts.bind(kShortcutPaste, ImGuiMod_Ctrl | ImGuiKey_V, [this]
        {
            if (mEditScene) pasteWithUndo(*mEditScene, mSelection, sharedUndoStack(), mClipboard, "Paste", mEditScene->findEntity(mEditRootId));
        });
        mShortcuts.bind("Duplicate", ImGuiMod_Ctrl | ImGuiKey_D, [this]
        {
            if (mEditScene) duplicateSelectionWithUndo(*mEditScene, mSelection, sharedUndoStack(), mEditScene->findEntity(mEditRootId));
        });
        mShortcuts.bind("Focus", ImGuiKey_F, [this]
        {
            if (Entity* entity = mSelection.getLastSelectedEntity()) mSceneView->focusEntity(entity->getGuid());
        });
        mShortcuts.bind("Rename", ImGuiKey_F2, [this] { mHierarchy->beginRenameSelected(); });
        rebuildScene();
    }

    PrefabEditorTab::~PrefabEditorTab()
    {
        sharedUndoStack().clear();
        mSelection.syncScene(nullptr);
        mHierarchy->setScene(nullptr);
        mSceneView->setScene(nullptr);
        mPreviewEnvironment.detach();
        mEditSceneRoot.reset();
        mEditScene = nullptr;
    }

    void PrefabEditorTab::rebuildScene()
    {
        sharedUndoStack().clear();
        mSelection.syncScene(nullptr);
        mHierarchy->setScene(nullptr);
        mSceneView->setScene(nullptr);
        mPreviewEnvironment.detach();
        mEditSceneRoot.reset();
        mEditScene = nullptr;
        mEditToTemplateId.clear();
        mEditRootId = Guid();
        mClipboard = {};

        mEditScene = createObject<Scene>(nullptr);
        mEditSceneRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mEditScene);
        if (mPrefab && mPrefab->getRootEntity())
        {
            CopyContext context;
            Copier copier(context);
            for (Entity* const& entity : mPrefab->getEntities())
                copier.allocate(entity, mEditScene);
            copier.copy();
            for (Entity* const& entity : mPrefab->getEntities())
            {
                Entity* copy = static_cast<Entity*>(context.findCopy(entity));
                mEditToTemplateId[copy->getGuid()] = entity->getGuid();
                mEditToTemplateId[copy->getTransform().getGuid()] = entity->getTransform().getGuid();
                for (Component* const& component : entity->getAllComponents())
                    mEditToTemplateId[context.findCopy(component)->getGuid()] = component->getGuid();
                for (size_t i = 0; i < entity->getChildCount(); ++i)
                    static_cast<Entity*>(context.findCopy(entity->getChild(i)))->setSiblingIndex(i);
            }
            mEditRootId = context.findCopy(mPrefab->getRootEntity())->getGuid();
            mBaseRevision = mPrefab->getRevision();
        }
        mHierarchy->setRootEntityId(mEditRootId);
        mHierarchy->setScene(mEditScene);
        mSceneView->setDefaultParentId(mEditRootId);
        mSceneView->setScene(mEditScene);
        mSelection.syncScene(mEditScene);
        mPreviewEnvironment.attach(*mEditScene);
        mLastAppliedUndoRevision = sharedUndoStack().getRevision();
        mApplyFailed = false;
    }

    bool PrefabEditorTab::hasUnsavedChanges() const
    {
        return sharedUndoStack().getRevision() != mLastAppliedUndoRevision;
    }

    bool PrefabEditorTab::applyChanges(std::optional<Guid> expectedRevision)
    {
        Entity* root = mEditScene ? mEditScene->findEntity(mEditRootId) : nullptr;
        if (!mPrefab || !root)
        {
            mApplyFailed = true;
            return false;
        }
        Prefab::ApplyResult result = mPrefab->applyFromSubtree(root, mEditToTemplateId, expectedRevision);
        if (result == Prefab::ApplyResult::RevisionConflict)
        {
            mConflictRequested = true;
            requestFocus();
            return false;
        }
        if (result != Prefab::ApplyResult::Success)
        {
            mApplyFailed = true;
            return false;
        }
        mBaseRevision = mPrefab->getRevision();
        mLastAppliedUndoRevision = sharedUndoStack().getRevision();
        getAsset().setDirty(true);
        mApplyFailed = false;
        return true;
    }

    bool PrefabEditorTab::applyPendingChanges()
    {
        return !hasUnsavedChanges() || applyChanges(mBaseRevision);
    }

    void PrefabEditorTab::onApplyBlocked(PendingApplyAction action, std::function<void()> resume)
    {
        if (mConflictRequested)
        {
            mPendingAction = action;
            mResumeAction = std::move(resume);
        }
    }

    void PrefabEditorTab::finishPendingAction()
    {
        std::optional<PendingApplyAction> action = mPendingAction;
        mPendingAction.reset();
        std::function<void()> resume = std::move(mResumeAction);
        mResumeAction = {};
        if (resume)
            resume();
        else if (action == PendingApplyAction::Save)
            save();
        else if (action == PendingApplyAction::Close)
            requestCloseContents();
    }

    void PrefabEditorTab::drawConflictPopup()
    {
        if (mConflictRequested)
        {
            ImGui::OpenPopup("Prefab revision conflict");
            mConflictRequested = false;
        }
        if (!ImGui::BeginPopupModal("Prefab revision conflict", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;
        ImGui::TextUnformatted("The Prefab changed after this editor was opened.");
        if (ImGui::Button("Overwrite Prefab"))
        {
            if (applyChanges(std::nullopt))
            {
                ImGui::CloseCurrentPopup();
                finishPendingAction();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reload from Prefab"))
        {
            rebuildScene();
            ImGui::CloseCurrentPopup();
            finishPendingAction();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            mPendingAction.reset();
            mResumeAction = {};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    float PrefabEditorTab::drawExtraChrome(float topReserved)
    {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 padding = ImGui::GetStyle().FramePadding;
        const float height = ImGui::GetFrameHeight() + padding.y * 2.0f;
        ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x, viewport->Pos.y + topReserved));
        ImGui::SetNextWindowSize(ImVec2(viewport->Size.x, height));
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoNavFocus;
        std::string name = "##PrefabToolbar." + getTabId();
        ImGui::Begin(name.c_str(), nullptr, flags);
        ImGui::PopStyleVar(2);
        ImGui::BeginDisabled(!hasUnsavedChanges());
        if (ImGui::Button("Apply"))
            applyPendingChanges();
        ImGui::EndDisabled();
        if (hasUnsavedChanges())
        {
            ImGui::SameLine();
            ImGui::TextUnformatted("Unapplied changes");
        }
        if (mApplyFailed)
        {
            ImGui::SameLine();
            ImGui::TextUnformatted("Cannot apply: check the subtree and its references.");
        }
        drawConflictPopup();
        ImGui::End();
        return height;
    }

    void PrefabEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);
        ImGuiID left = 0, center = 0, right = 0;
        ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Left, 0.22f, &left, &center);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.30f, &right, &center);
        ImGui::DockBuilderDockWindow(mHierarchy->getLabel().c_str(), left);
        ImGui::DockBuilderDockWindow(mSceneView->getLabel().c_str(), center);
        ImGui::DockBuilderDockWindow(mInspector->getLabel().c_str(), right);
    }

    void PrefabEditorTab::drawWindows()
    {
        if (mEditScene)
        {
            mSelection.syncScene(mEditScene);
            mPreviewEnvironment.syncWithScene(*mEditScene);
            mEditScene->tick(ImGui::GetIO().DeltaTime);
        }
        mHierarchy->draw();
        mSceneView->draw();
        mInspector->draw();
    }

    void PrefabEditorTab::collectPrepareTextures(std::vector<TextureProxyHandle>& out)
    {
        mHierarchy->collectPrepareTextures(out);
        mSceneView->collectPrepareTextures(out);
        mInspector->collectPrepareTextures(out);
    }

    void PrefabEditorTab::onDeactivated()
    {
        mHierarchy->notifyDeactivated();
        mSceneView->notifyDeactivated();
        mInspector->notifyDeactivated();
    }
}
