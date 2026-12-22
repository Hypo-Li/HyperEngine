#pragma once
#include "../AssetEditorWindow.h"

#include <Engine/Physics/PhysicsMaterial.h>

namespace hyp::ed
{
    class ThumbnailProvider;
    class AssetBrowser;
    class UndoStack;

    class PhysicsMaterialEditor final : public AssetEditorWindow
    {
    public:
        PhysicsMaterialEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);

    protected:
        void onDraw() override;

    private:
        ThumbnailProvider& mIconProvider;
        AssetBrowser& mAssetBrowser;
        PhysicsMaterial* mMaterial = nullptr;
    };
}
