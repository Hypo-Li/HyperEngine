#include "PhysicsMaterialEditorTab.h"
#include "PhysicsMaterialEditor.h"

#include <Core/Asset/Asset.h>

#include <imgui_internal.h>

namespace hyp::ed
{
    PhysicsMaterialEditorTab::PhysicsMaterialEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorTab(asset),
        mEditor(std::make_unique<PhysicsMaterialEditor>(asset, sharedUndoStack(), iconProvider, assetBrowser))
    {
    }

    PhysicsMaterialEditorTab::~PhysicsMaterialEditorTab() = default;

    void PhysicsMaterialEditorTab::save()
    {
        AssetEditorTab::save();
        if (!getAsset().isDirty())
            sharedUndoStack().markSaved();
    }

    void PhysicsMaterialEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        ImGui::DockBuilderDockWindow(mEditor->getLabel().c_str(), dockspaceId);
    }

    void PhysicsMaterialEditorTab::drawWindows()
    {
        mEditor->draw();
    }
}
