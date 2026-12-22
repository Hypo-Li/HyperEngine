#include "MaterialTemplateEditorTab.h"
#include "MaterialTemplateEditor.h"
#include "../AssetPreviewWindow.h"

#include <imgui_internal.h>

namespace hyp::ed
{
    MaterialTemplateEditorTab::MaterialTemplateEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorTab(asset),
        mEditor(std::make_unique<MaterialTemplateEditor>(asset, sharedUndoStack(), iconProvider, assetBrowser)),
        mPreview(createMaterialPreviewWindow(asset, sharedUndoStack()))
    {
    }

    MaterialTemplateEditorTab::~MaterialTemplateEditorTab() = default;

    bool MaterialTemplateEditorTab::hasUnsavedChanges() const
    {
        return mEditor->needsApply();
    }

    bool MaterialTemplateEditorTab::applyPendingChanges()
    {
        mEditor->applyPendingChanges();
        return true;
    }

    void MaterialTemplateEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        dockPreviewWithRightPane(dockspaceId, mPreview->getLabel(), mEditor->getLabel(), kMaterialDetailsPaneRatio);
    }

    void MaterialTemplateEditorTab::drawWindows()
    {
        mEditor->draw();

        if (!isCloseRequested())
            mPreview->draw();
    }
}
