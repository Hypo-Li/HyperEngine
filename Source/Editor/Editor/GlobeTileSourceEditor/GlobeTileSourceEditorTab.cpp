#include "GlobeTileSourceEditorTab.h"
#include "GlobeTileSourceEditor.h"

#include <Core/Asset/Asset.h>

#include <imgui_internal.h>

namespace hyp::ed
{
    GlobeTileSourceEditorTab::GlobeTileSourceEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorTab(asset),
        mEditor(std::make_unique<GlobeTileSourceEditor>(asset, sharedUndoStack(), iconProvider, assetBrowser))
    {
    }

    GlobeTileSourceEditorTab::~GlobeTileSourceEditorTab() = default;

    void GlobeTileSourceEditorTab::save()
    {
        AssetEditorTab::save();
        if (!getAsset().isDirty())
            sharedUndoStack().markSaved();
    }

    void GlobeTileSourceEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        ImGui::DockBuilderDockWindow(mEditor->getLabel().c_str(), dockspaceId);
    }

    void GlobeTileSourceEditorTab::drawWindows()
    {
        mEditor->draw();
    }
}
