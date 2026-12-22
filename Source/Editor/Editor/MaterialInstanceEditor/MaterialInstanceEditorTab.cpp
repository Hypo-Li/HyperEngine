#include "MaterialInstanceEditorTab.h"
#include "MaterialInstanceEditor.h"
#include "../AssetPreviewWindow.h"

#include <imgui_internal.h>

namespace hyp::ed
{
    MaterialInstanceEditorTab::MaterialInstanceEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorTab(asset),
        mEditor(std::make_unique<MaterialInstanceEditor>(asset, sharedUndoStack(), iconProvider, assetBrowser)),
        mPreview(createMaterialPreviewWindow(asset, sharedUndoStack()))
    {
    }

    MaterialInstanceEditorTab::~MaterialInstanceEditorTab() = default;

    void MaterialInstanceEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        dockPreviewWithRightPane(dockspaceId, mPreview->getLabel(), mEditor->getLabel(), kMaterialDetailsPaneRatio);
    }

    void MaterialInstanceEditorTab::drawWindows()
    {
        mEditor->draw();

        if (!isCloseRequested())
            mPreview->draw();
    }
}
