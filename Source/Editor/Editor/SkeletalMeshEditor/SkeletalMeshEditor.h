#pragma once
#include "../MeshEditorWindow.h"

namespace hyp
{
    class SkeletalMeshRenderer;
}

namespace hyp::ed
{
    class SkeletalMeshEditor final : public MeshEditorWindow
    {
    public:
        SkeletalMeshEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser, SkeletalMeshRenderer* previewRenderer);

    protected:
        void onDraw() override;

    private:
        void drawAnimation();

    private:
        SkeletalMeshRenderer* mPreviewRenderer;
    };
}
