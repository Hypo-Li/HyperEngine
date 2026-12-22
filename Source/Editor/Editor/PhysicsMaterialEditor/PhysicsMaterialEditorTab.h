#pragma once
#include "../AssetEditorTab.h"

#include <memory>

namespace hyp
{
    class Asset;
}

namespace hyp::ed
{
    class PhysicsMaterialEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class PhysicsMaterialEditorTab final : public AssetEditorTab
    {
    public:
        PhysicsMaterialEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~PhysicsMaterialEditorTab() override;

        void save() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        std::unique_ptr<PhysicsMaterialEditor> mEditor;
    };
}
