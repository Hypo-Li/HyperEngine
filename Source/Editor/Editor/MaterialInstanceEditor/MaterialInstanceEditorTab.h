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
    class MaterialInstanceEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class MaterialInstanceEditorTab : public AssetEditorTab
    {
    public:
        MaterialInstanceEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~MaterialInstanceEditorTab() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        std::unique_ptr<MaterialInstanceEditor> mEditor;
        std::unique_ptr<AssetPreviewWindow> mPreview;
    };
}
