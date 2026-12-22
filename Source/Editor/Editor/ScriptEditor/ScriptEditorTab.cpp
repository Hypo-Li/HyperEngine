#include "ScriptEditorTab.h"
#include "ScriptEditor.h"

#include <imgui_internal.h>

namespace hyp::ed
{
    ScriptEditorTab::ScriptEditorTab(Asset& asset, ThumbnailProvider&, AssetBrowser&) :
        AssetEditorTab(asset),
        mEditor(std::make_unique<ScriptEditor>(asset, sharedUndoStack()))
    {
    }

    ScriptEditorTab::~ScriptEditorTab() = default;

    bool ScriptEditorTab::hasUnsavedChanges() const
    {
        return mEditor->needsApply();
    }

    bool ScriptEditorTab::applyPendingChanges()
    {
        mEditor->applyPendingChanges();
        return true;
    }

    void ScriptEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        ImGui::DockBuilderDockWindow(mEditor->getLabel().c_str(), dockspaceId);
    }

    void ScriptEditorTab::drawWindows()
    {
        mEditor->draw();
    }
}
