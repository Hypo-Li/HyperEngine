#pragma once
#include "../AssetEditorTab.h"

#include <memory>

namespace hyp
{
    class Asset;
}

namespace hyp::ed
{
    class ScriptEditor;
    class ThumbnailProvider;
    class AssetBrowser;

    class ScriptEditorTab final : public AssetEditorTab
    {
    public:
        ScriptEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);
        ~ScriptEditorTab() override;

        bool hasUnsavedChanges() const override;
        bool applyPendingChanges() override;

    protected:
        void buildDefaultLayout(ImGuiID dockspaceId) override;
        void drawWindows() override;

    private:
        std::unique_ptr<ScriptEditor> mEditor;
    };
}
