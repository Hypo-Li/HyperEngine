#include "PhysicsMaterialEditor.h"
#include "PhysicsMaterialEditorTab.h"
#include "../AssetEditorRegistry.h"
#include "../PropertyEditor/PropertyEditor.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Core/Common/LogSystem.h>

#include <imgui.h>

namespace hyp::ed
{
    namespace
    {
        AssetEditorRegistrar<PhysicsMaterial, PhysicsMaterialEditorTab> gRegistrar;
    }

    PhysicsMaterialEditor::PhysicsMaterialEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorWindow(asset, undoStack),
        mIconProvider(iconProvider),
        mAssetBrowser(assetBrowser),
        mMaterial(asset.getOrLoadRootObject<PhysicsMaterial>())
    {
    }

    void PhysicsMaterialEditor::onDraw()
    {
        if (!mMaterial)
        {
            ImGui::TextDisabled("Physics material failed to load.");
            return;
        }

        ImGui::BeginDisabled(!getAsset().isDirty());
        if (ImGui::Button("Save"))
        {
            if (getAsset().save())
                undoStack().markSaved();
            else
                LOG_ERROR("Failed to save Physics Material asset '{}'.", getAsset().getPath());
        }
        ImGui::EndDisabled();
        ImGui::Spacing();

        PropertyEditContext context{
            *mMaterial,
            [asset = &getAsset()]() -> Object* { return asset->getOrLoadRootObject<PhysicsMaterial>(); },
            undoStack(),
            mAssetBrowser,
            mIconProvider
        };
        if (drawObjectProperties(context, "PhysicsMaterialProperties") == 0)
            ImGui::TextDisabled("No editable properties.");

        getAsset().setDirty(undoStack().isModified());
    }
}
