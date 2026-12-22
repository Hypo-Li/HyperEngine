#pragma once
#include "../AssetEditorTab.h"

#include <memory>

namespace hyp
{
    class Asset;
}

namespace hyp::ed
{
    class AssetPreviewWindow;
    class MaterialTemplateEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class MaterialTemplateEditorTab : public AssetEditorTab
    {
    public:
        MaterialTemplateEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~MaterialTemplateEditorTab() override;

        bool hasUnsavedChanges() const override;
        bool applyPendingChanges() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        std::unique_ptr<MaterialTemplateEditor> mEditor;
        std::unique_ptr<AssetPreviewWindow> mPreview;
    };
}
