#pragma once
#include "../AssetEditorWindow.h"

#include <Engine/Geospatial/GlobeTileSource.h>

namespace hyp::ed
{
    class ThumbnailProvider;
    class AssetBrowser;
    class UndoStack;

    class GlobeTileSourceEditor final : public AssetEditorWindow
    {
    public:
        GlobeTileSourceEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);

    protected:
        void onDraw() override;

    private:
        ThumbnailProvider& mIconProvider;
        AssetBrowser& mAssetBrowser;
        GlobeTileSource* mSource = nullptr;
    };
}
