#include "MeshEditorWindow.h"
#include "AssetComboEd.h"
#include "UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Context.h>
#include <Engine/Material/Material.h>

#include <HypImGui/ImGuiPropertyWidgets.h>

#include <imgui.h>

#include <string>

namespace hyp::ed
{
    MeshEditorWindow::MeshEditorWindow(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorWindow(asset, undoStack, kDetailsWindowRole),
        mIconProvider(iconProvider),
        mAssetBrowser(assetBrowser),
        mMesh(asset.getOrLoadRootObject<Mesh>())
    {
    }

    void MeshEditorWindow::drawMaterialSlots()
    {
        ImGui::SeparatorText("Materials");

        uint32_t slotCount = mMesh->getMaterialCount();
        if (slotCount == 0)
        {
            ImGui::TextDisabled("No material slots.");
            return;
        }

        AssetManager& assetManager = Context::get().getAssetManager();
        if (!BeginPropertyTable("MeshMaterialSlots", ImGuiTableFlags_BordersInnerH))
            return;

        for (uint32_t i = 0; i < slotCount; ++i)
        {
            std::string label = "Material " + std::to_string(i);
            BeginPropertyRow(label.c_str(), 2.0f);

            Material* material = mMesh->getMaterial(i);
            Guid guidBefore = material ? material->getGuid() : Guid();
            Guid guid = guidBefore;

            ImGui::PushID(static_cast<int>(i));
            bool changed = AssetComboEd("##Material", assetManager, Material::staticClass(), true, guid, mAssetBrowser, mIconProvider);
            ImGui::PopID();

            if (changed && guid.isValid() && !(guid == guidBefore))
            {
                applyMaterialSlot(i, guid);
                undoStack().push("Change Mesh Material",
                    [this, i, guidBefore]() { applyMaterialSlot(i, guidBefore); },
                    [this, i, guid]() { applyMaterialSlot(i, guid); });
            }
        }

        EndPropertyTable();
    }

    void MeshEditorWindow::drawSave()
    {
        ImGui::BeginDisabled(!getAsset().isDirty());
        if (ImGui::Button("Save"))
            getAsset().save();
        ImGui::EndDisabled();
    }

    void MeshEditorWindow::applyMaterialSlot(uint32_t slotIndex, Guid materialGuid)
    {
        Asset* materialAsset = materialGuid.isValid() ? Context::get().getAssetManager().getAsset(materialGuid) : nullptr;
        Material* material = materialAsset ? materialAsset->getOrLoadRootObject<Material>() : nullptr;
        if (!material)
            return;

        mMesh->setMaterialSlot(slotIndex, material);
        getAsset().setDirty(true);
    }
}
