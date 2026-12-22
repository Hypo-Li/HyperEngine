#include "GlobeTileSourceEditor.h"
#include "GlobeTileSourceEditorTab.h"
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
        AssetEditorRegistrar<GlobeTileSource, GlobeTileSourceEditorTab> gRegistrar;
    }

    GlobeTileSourceEditor::GlobeTileSourceEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorWindow(asset, undoStack),
        mIconProvider(iconProvider),
        mAssetBrowser(assetBrowser),
        mSource(asset.getOrLoadRootObject<GlobeTileSource>())
    {
    }

    void GlobeTileSourceEditor::onDraw()
    {
        if (!mSource)
        {
            ImGui::TextDisabled("Globe tile source failed to load.");
            return;
        }

        ImGui::BeginDisabled(!getAsset().isDirty());
        if (ImGui::Button("Save"))
        {
            if (getAsset().save())
                undoStack().markSaved();
            else
                LOG_ERROR("Failed to save Globe Tile Source asset '{}'.", getAsset().getPath());
        }
        ImGui::EndDisabled();
        ImGui::Spacing();

        PropertyEditContext context{
            *mSource,
            [asset = &getAsset()]() -> Object* { return asset->getOrLoadRootObject<GlobeTileSource>(); },
            undoStack(),
            mAssetBrowser,
            mIconProvider
        };
        if (drawObjectProperties(context, "GlobeTileSourceProperties") == 0)
            ImGui::TextDisabled("No editable properties.");

        getAsset().setDirty(undoStack().isModified());
    }
}
