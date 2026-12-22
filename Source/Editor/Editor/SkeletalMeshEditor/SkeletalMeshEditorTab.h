#pragma once
#include "../AssetEditorTab.h"

#include <memory>

namespace hyp
{
    class Asset;
    class SkeletalMeshRenderer;
}

namespace hyp::ed
{
    class AssetPreviewWindow;
    class SkeletalMeshEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class SkeletalMeshEditorTab : public AssetEditorTab
    {
    public:
        SkeletalMeshEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~SkeletalMeshEditorTab() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        SkeletalMeshRenderer* mPreviewRenderer = nullptr;
        std::unique_ptr<AssetPreviewWindow> mPreview;
        std::unique_ptr<SkeletalMeshEditor> mEditor;
    };
}
