#pragma once
#include "AssetEditorWindow.h"

#include <Core/Common/Guid.h>
#include <Engine/Mesh/Mesh.h>

namespace hyp::ed
{
    class ThumbnailProvider;
    class AssetBrowser;
    class UndoStack;

    class MeshEditorWindow : public AssetEditorWindow
    {
    protected:
        MeshEditorWindow(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);

        Mesh* getMesh() const noexcept
        {
            return mMesh;
        }

        ThumbnailProvider& getIconProvider() const noexcept
        {
            return mIconProvider;
        }

        AssetBrowser& getAssetBrowser() const noexcept
        {
            return mAssetBrowser;
        }

        void drawMaterialSlots();
        void drawSave();

    private:
        void applyMaterialSlot(uint32_t slotIndex, Guid materialGuid);

    private:
        ThumbnailProvider& mIconProvider;
        AssetBrowser& mAssetBrowser;
        Mesh* mMesh = nullptr;
    };
}
