#include "StaticMeshEditorTab.h"
#include "StaticMeshEditor.h"
#include "../AssetPreviewWindow.h"

#include <Core/Asset/Asset.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Mesh/StaticMesh.h>

#include <imgui_internal.h>

namespace hyp::ed
{
    namespace
    {
        std::unique_ptr<AssetPreviewWindow> createPreviewWindow(Asset& asset, UndoStack& undoStack)
        {
            Scene* scene = createPreviewScene();
            auto window = std::make_unique<AssetPreviewWindow>(asset, undoStack, scene);

            StaticMesh* mesh = asset.getOrLoadRootObject<StaticMesh>();
            if (mesh)
            {
                scene->createEntity("Mesh")->addComponent<StaticMeshRenderer>()->setMesh(mesh);
                window->frameBounds(mesh->getOrUpdateBounds().getBox());
            }
            return window;
        }
    }

    StaticMeshEditorTab::StaticMeshEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorTab(asset),
        mPreview(createPreviewWindow(asset, sharedUndoStack())),
        mEditor(std::make_unique<StaticMeshEditor>(asset, sharedUndoStack(), iconProvider, assetBrowser))
    {
    }

    StaticMeshEditorTab::~StaticMeshEditorTab() = default;

    void StaticMeshEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        dockPreviewWithRightPane(dockspaceId, mPreview->getLabel(), mEditor->getLabel(), kMeshDetailsPaneRatio);
    }

    void StaticMeshEditorTab::drawWindows()
    {
        // 请求关闭的这一帧 tab 紧接着就会被销毁, 此时再 tick 预览场景会让已入队的渲染 pass 引用到被销毁的 SceneProxy
        if (isCloseRequested())
            return;

        mPreview->draw();
        mEditor->draw();
    }
}
