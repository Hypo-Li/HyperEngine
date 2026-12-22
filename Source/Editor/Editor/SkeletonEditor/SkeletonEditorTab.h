#pragma once
#include "../AssetEditorTab.h"

#include <memory>

namespace hyp
{
    class Asset;
}

namespace hyp::ed
{
    class SkeletonEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class SkeletonEditorTab : public AssetEditorTab
    {
    public:
        SkeletonEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~SkeletonEditorTab() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        std::unique_ptr<SkeletonEditor> mEditor;
    };
}
