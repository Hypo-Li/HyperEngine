#pragma once
#include "../MeshEditorWindow.h"

namespace hyp
{
    class StaticMesh;
}

namespace hyp::ed
{
    class StaticMeshEditor final : public MeshEditorWindow
    {
    public:
        StaticMeshEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser);

    protected:
        void onDraw() override;

    private:
        void drawVirtualGeometry(StaticMesh& mesh);

        void applyVirtualGeometry(bool enabled);
    };
}
