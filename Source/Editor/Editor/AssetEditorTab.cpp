#include "AssetEditorTab.h"

#include <Core/Asset/Asset.h>
#include <Core/Common/LogSystem.h>

#include <imgui_internal.h>

namespace hyp::ed
{
    AssetEditorTab::AssetEditorTab(Asset& asset) :
        EditorTab(asset.getRootGuid().toString()),
        mAsset(asset),
        mRootObject(asset.getOrLoadRootObject()),
        mRoot(GarbageCollector::get(), mRootObject)
    {
    }

    std::string AssetEditorTab::getTitle() const
    {
        return std::string(mAsset.getName().toStringView()) + (mAsset.isDirty() ? " *" : "");
    }

    void AssetEditorTab::save()
    {
        if (hasUnsavedChanges() && !applyPendingChanges())
        {
            onApplyBlocked(PendingApplyAction::Save);
            return;
        }

        if (mAsset.isDirty() && !mAsset.save())
            LOG_ERROR("Failed to save asset '{}'.", mAsset.getPath());
    }

    Guid AssetEditorTab::getTargetGuid() const noexcept
    {
        return mAsset.getRootGuid();
    }

    void AssetEditorTab::dockPreviewWithRightPane(ImGuiID dockspaceId, const std::string& previewLabel, const std::string& rightLabel, float rightPaneRatio)
    {
        ImVec2 size = ImGui::GetMainViewport()->Size;
        ImGui::DockBuilderSetNodeSize(dockspaceId, size);

        ImGuiID rightId = 0;
        ImGuiID mainId = 0;
        ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, rightPaneRatio, &rightId, &mainId);
        ImGui::DockBuilderDockWindow(previewLabel.c_str(), mainId);
        ImGui::DockBuilderGetNode(mainId)->LocalFlags |= ImGuiDockNodeFlags_HiddenTabBar;
        ImGui::DockBuilderDockWindow(rightLabel.c_str(), rightId);
    }
}
