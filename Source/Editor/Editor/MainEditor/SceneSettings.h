#pragma once
#include "../EditorWindow.h"
#include "../UndoStack.h"

namespace hyp
{
    class Engine;
}

namespace hyp::ed
{
    class AssetBrowser;
    class ThumbnailProvider;

    class SceneSettings : public EditorWindow
    {
    public:
        SceneSettings(Engine& engine, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);

        void onDraw() override;

        UndoStack* getUndoStack() noexcept override
        {
            return &mUndoStack;
        }

    private:
        Engine& mEngine;
        UndoStack& mUndoStack;
        ThumbnailProvider& mIconProvider;
        AssetBrowser& mAssetBrowser;
    };
}
