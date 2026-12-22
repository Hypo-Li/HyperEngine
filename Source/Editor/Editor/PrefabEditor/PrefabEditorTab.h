#pragma once
#include "../AssetEditorTab.h"
#include "../MainEditor/SceneEditActions.h"
#include "../PreviewEnvironment.h"
#include "../SceneSelection.h"
#include "../ShortcutTable.h"

#include <Core/Common/RefCounted.h>
#include <Engine/Framework/Prefab.h>
#include <Engine/Framework/Scene.h>

#include <memory>
#include <optional>
#include <unordered_map>

namespace hyp::ed
{
    class AssetBrowser;
    class Hierarchy;
    class Inspector;
    class SceneView;
    class ThumbnailProvider;

    class PrefabEditorTab final : public AssetEditorTab
    {
    public:
        PrefabEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~PrefabEditorTab() override;

        bool hasUnsavedChanges() const override;
        bool applyPendingChanges() override;
        void onApplyBlocked(PendingApplyAction action, std::function<void()> resume = {}) override;
        void collectPrepareTextures(std::vector<TextureProxyHandle>& out) override;
        void onDeactivated() override;

    protected:
        float drawExtraChrome(float topReserved) override;
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        void rebuildScene();
        bool applyChanges(std::optional<Guid> expectedRevision);
        void drawConflictPopup();
        void finishPendingAction();

        Prefab* mPrefab = nullptr;
        Scene* mEditScene = nullptr;
        std::unique_ptr<GCScopeRoot> mEditSceneRoot;
        Guid mEditRootId;
        Guid mBaseRevision;
        uint64_t mLastAppliedUndoRevision = 0;
        std::unordered_map<Guid, Guid> mEditToTemplateId;
        SceneSelection mSelection;
        ShortcutTable mShortcuts{ ShortcutTable::Route::Focused };
        EntityClipboard mClipboard;
        PreviewEnvironment mPreviewEnvironment;
        std::unique_ptr<Hierarchy> mHierarchy;
        std::unique_ptr<SceneView> mSceneView;
        std::unique_ptr<Inspector> mInspector;
        std::optional<PendingApplyAction> mPendingAction;
        std::function<void()> mResumeAction;
        bool mConflictRequested = false;
        bool mApplyFailed = false;
    };
}
