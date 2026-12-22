#include "SkeletonEditorTab.h"
#include "SkeletonEditor.h"

#include <imgui_internal.h>

namespace hyp::ed
{
    SkeletonEditorTab::SkeletonEditorTab(Asset& asset, ThumbnailProvider&, AssetBrowser&) :
        AssetEditorTab(asset),
        mEditor(std::make_unique<SkeletonEditor>(asset, sharedUndoStack()))
    {
    }

    SkeletonEditorTab::~SkeletonEditorTab() = default;

    void SkeletonEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        ImGui::DockBuilderDockWindow(mEditor->getLabel().c_str(), dockspaceId);
    }

    void SkeletonEditorTab::drawWindows()
    {
        mEditor->draw();
    }
}
