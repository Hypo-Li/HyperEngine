#include "StaticMeshEditor.h"
#include "StaticMeshEditorTab.h"
#include "../AssetEditorRegistry.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Engine/Mesh/StaticMesh.h>

#include <HypImGui/ImGuiPropertyWidgets.h>

#include <imgui.h>

namespace hyp::ed
{
    namespace
    {
        AssetEditorRegistrar<StaticMesh, StaticMeshEditorTab> gRegistrar;
    }

    StaticMeshEditor::StaticMeshEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        MeshEditorWindow(asset, undoStack, iconProvider, assetBrowser)
    {
    }

    void StaticMeshEditor::onDraw()
    {
        if (!getMesh())
        {
            ImGui::TextDisabled("Static mesh failed to load.");
            return;
        }

        drawMaterialSlots();
        ImGui::Spacing();
        drawVirtualGeometry(*static_cast<StaticMesh*>(getMesh()));
        ImGui::Spacing();
        drawSave();
    }

    void StaticMeshEditor::drawVirtualGeometry(StaticMesh& mesh)
    {
        ImGui::SeparatorText("Virtual Geometry");

        if (BeginPropertyTable("MeshVirtualGeometry", ImGuiTableFlags_BordersInnerH))
        {
            BeginPropertyRow("Enabled");
            bool enabled = mesh.isVirtualGeometry();
            if (ImGui::Checkbox("##VirtualGeometry", &enabled))
            {
                const bool before = !enabled;
                applyVirtualGeometry(enabled);
                undoStack().push("Change Virtual Geometry",
                    [this, before]() { applyVirtualGeometry(before); },
                    [this, enabled]() { applyVirtualGeometry(enabled); });
            }
            EndPropertyTable();
        }
    }

    void StaticMeshEditor::applyVirtualGeometry(bool enabled)
    {
        static_cast<StaticMesh*>(getMesh())->setVirtualGeometry(enabled);
        getAsset().setDirty(true);
    }
}
