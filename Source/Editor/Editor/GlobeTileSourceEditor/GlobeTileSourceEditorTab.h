#pragma once
#include "../AssetEditorTab.h"

#include <memory>

namespace hyp
{
    class Asset;
}

namespace hyp::ed
{
    class GlobeTileSourceEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class GlobeTileSourceEditorTab final : public AssetEditorTab
    {
    public:
        GlobeTileSourceEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~GlobeTileSourceEditorTab() override;

        void save() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        std::unique_ptr<GlobeTileSourceEditor> mEditor;
    };
}
