#include "InputMappingEditorTab.h"
#include "InputMappingEditor.h"

#include <imgui_internal.h>

namespace hyp::ed
{
    InputMappingEditorTab::InputMappingEditorTab(Asset& asset, ThumbnailProvider&, AssetBrowser&) :
        AssetEditorTab(asset),
        mEditor(std::make_unique<InputMappingEditor>(asset, sharedUndoStack()))
    {
    }

    InputMappingEditorTab::~InputMappingEditorTab() = default;

    void InputMappingEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        ImGui::DockBuilderDockWindow(mEditor->getLabel().c_str(), dockspaceId);
    }

    void InputMappingEditorTab::drawWindows()
    {
        mEditor->draw();
    }
}
