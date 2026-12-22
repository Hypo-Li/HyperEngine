#pragma once
#include "../AssetEditorTab.h"

#include <memory>

namespace hyp
{
    class Asset;
}

namespace hyp::ed
{
    class InputMappingEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class InputMappingEditorTab final : public AssetEditorTab
    {
    public:
        InputMappingEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~InputMappingEditorTab() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        std::unique_ptr<InputMappingEditor> mEditor;
    };
}
