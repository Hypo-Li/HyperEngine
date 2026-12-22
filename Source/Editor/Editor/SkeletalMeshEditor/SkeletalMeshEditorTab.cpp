#include "SkeletalMeshEditorTab.h"
#include "SkeletalMeshEditor.h"
#include "../AssetPreviewWindow.h"

#include <Core/Asset/Asset.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Mesh/SkeletalMesh.h>

#include <imgui_internal.h>

namespace hyp::ed
{
    namespace
    {
        std::unique_ptr<AssetPreviewWindow> createPreviewWindow(Asset& asset, UndoStack& undoStack, SkeletalMeshRenderer*& outRenderer)
        {
            Scene* scene = createPreviewScene();
            scene->setPlayState(PlayState::Playing);
            auto window = std::make_unique<AssetPreviewWindow>(asset, undoStack, scene);

            SkeletalMesh* mesh = asset.getOrLoadRootObject<SkeletalMesh>();
            if (mesh)
            {
                outRenderer = scene->createEntity("Mesh")->addComponent<SkeletalMeshRenderer>();
                outRenderer->setMesh(mesh);
                window->frameBounds(mesh->getOrUpdateBounds().getBox());
            }
            return window;
        }
    }

    SkeletalMeshEditorTab::SkeletalMeshEditorTab(Asset& asset, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        AssetEditorTab(asset),
        mPreview(createPreviewWindow(asset, sharedUndoStack(), mPreviewRenderer)),
        mEditor(std::make_unique<SkeletalMeshEditor>(asset, sharedUndoStack(), iconProvider, assetBrowser, mPreviewRenderer))
    {
    }

    SkeletalMeshEditorTab::~SkeletalMeshEditorTab() = default;

    void SkeletalMeshEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        dockPreviewWithRightPane(dockspaceId, mPreview->getLabel(), mEditor->getLabel(), kMeshDetailsPaneRatio);
    }

    void SkeletalMeshEditorTab::drawWindows()
    {
        if (isCloseRequested())
            return;

        mPreview->draw();
        mEditor->draw();
    }
}
