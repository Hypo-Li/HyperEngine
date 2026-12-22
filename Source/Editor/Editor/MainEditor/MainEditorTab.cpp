#include "MainEditorTab.h"
#include "AssetBrowser.h"
#include "Inspector.h"
#include "Hierarchy.h"
#include "SceneSettings.h"
#include "SceneView.h"
#include "LogWindow.h"
#include "Profiler.h"
#include "PythonWindow.h"
#include "McpWindow.h"
#include "../Editor.h"
#include "../SceneSelection.h"
#include "../UndoStack.h"

#include <Engine/Engine.h>
#include <Engine/Framework/Scene.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <functional>
#include <string_view>

namespace hyp::ed
{
    MainEditorTab::MainEditorTab(Editor& editor, Engine& engine, SceneSelection& selection, UndoStack& undoStack,
        ThumbnailProvider& iconProvider, AssetEditorTabHost& tabHost) :
        EditorTab("Main"),
        mEditor(editor),
        mToolbar(editor),
        mSceneEditShortcuts(ShortcutTable::Route::Focused),
        // AssetBrowser 要先于 Inspector 构造: 它会把它转发给各个
        // ComponentPanel(见 AssetComboEd), 需要一个已经存在的实例可传。
        mAssetBrowser(std::make_unique<AssetBrowser>(editor, iconProvider, tabHost)),
        mInspector(std::make_unique<Inspector>(selection, undoStack, iconProvider, *mAssetBrowser)),
        mHierarchy(std::make_unique<Hierarchy>(engine.getScene(), selection, undoStack, mSceneEditShortcuts, mClipboard)),
        mSceneSettings(std::make_unique<SceneSettings>(engine, undoStack, iconProvider, *mAssetBrowser)),
        mSceneView(std::make_unique<SceneView>(engine.getScene(), selection, undoStack, mSceneEditShortcuts)),
        mLogWindow(std::make_unique<LogWindow>()),
        mProfiler(std::make_unique<Profiler>(engine))
#if HYP_WITH_PYTHON
        , mPythonWindow(std::make_unique<PythonWindow>(engine, editor.getPythonHost()))
        , mMcpWindow(std::make_unique<McpWindow>(editor.getMcpServer()))
#endif
    {
        mWindows = { mAssetBrowser.get(), mInspector.get(), mHierarchy.get(), mSceneSettings.get(), mSceneView.get(), mLogWindow.get(), mProfiler.get() };

        mHierarchy->setFocusCallback([this](Guid entityId) { mSceneView->focusEntity(entityId); });
        mSceneView->setSelectionCallback([this](Guid entityId) { mHierarchy->scrollToEntity(entityId); });

        Engine* enginePtr = &engine;
        SceneSelection* selectionPtr = &selection;
        UndoStack* undoStackPtr = &undoStack;
        auto bindSceneEdit = [this, enginePtr](std::string_view name, ImGuiKeyChord chord, std::function<void(Scene&)> action)
        {
            mSceneEditShortcuts.bind(name, chord,
                [enginePtr, action = std::move(action)]
                {
                    Scene* scene = enginePtr->getScene();
                    if (scene && scene->getPlayState() == PlayState::Stopped)
                        action(*scene);
                });
        };

        bindSceneEdit(kShortcutDelete, ImGuiKey_Delete,
            [selectionPtr, undoStackPtr](Scene& scene) { deleteSelectionWithUndo(scene, *selectionPtr, *undoStackPtr); });
        bindSceneEdit("Hide", ImGuiKey_H,
            [selectionPtr, undoStackPtr](Scene& scene) { hideSelectionInEditor(scene, *selectionPtr, *undoStackPtr); });
        bindSceneEdit("ShowAll", ImGuiMod_Alt | ImGuiKey_H,
            [undoStackPtr](Scene& scene) { showAllInEditor(scene, *undoStackPtr); });
        bindSceneEdit(kShortcutCopy, ImGuiMod_Ctrl | ImGuiKey_C,
            [this, selectionPtr](Scene& scene) { copySelection(scene, *selectionPtr, mClipboard); });
        bindSceneEdit(kShortcutPaste, ImGuiMod_Ctrl | ImGuiKey_V,
            [this, selectionPtr, undoStackPtr](Scene& scene) { pasteWithUndo(scene, *selectionPtr, *undoStackPtr, mClipboard, "Paste"); });
        bindSceneEdit("Duplicate", ImGuiMod_Ctrl | ImGuiKey_D,
            [selectionPtr, undoStackPtr](Scene& scene) { duplicateSelectionWithUndo(scene, *selectionPtr, *undoStackPtr); });
        bindSceneEdit("Focus", ImGuiKey_F,
            [this, selectionPtr](Scene&)
            {
                if (Entity* entity = selectionPtr->getLastSelectedEntity())
                    mSceneView->focusEntity(entity->getGuid());
            });
        bindSceneEdit("Rename", ImGuiKey_F2,
            [this](Scene&) { mHierarchy->beginRenameSelected(); });

#if HYP_WITH_PYTHON
        mPythonWindow->setOpen(false);
        mWindows.push_back(mPythonWindow.get());
        mMcpWindow->setOpen(false);
        mWindows.push_back(mMcpWindow.get());
#endif

        // 只有这 8 个常驻窗口需要"关闭=隐藏, 能从 Window 菜单重新打开"这套机制, 见
        // EditorWindow::setShowCloseButton() 的说明。
        for (EditorWindow* window : mWindows)
        {
            window->setShowCloseButton(true);
            window->setNoFocusOnAppearing(true);
        }
    }

    MainEditorTab::~MainEditorTab() = default;

    void MainEditorTab::setScene(Scene* scene) noexcept
    {
        mSceneView->setScene(scene);
        mHierarchy->setScene(scene);
    }

    UndoStack* MainEditorTab::getUndoStack() noexcept
    {
        for (EditorWindow* window : mWindows)
            if (window->isFocused())
                return window->getUndoStack();
        return nullptr;
    }

    void MainEditorTab::save()
    {
        if (mEditor.getPlayState() == PlayState::Stopped)
            mEditor.saveCurrentScene();
    }

    void MainEditorTab::drawWindowMenu()
    {
        for (EditorWindow* window : mWindows)
        {
            bool open = window->isOpen();
            if (ImGui::MenuItem(window->getTitle().c_str(), nullptr, &open))
            {
                window->setOpen(open);
                if (open)
                    window->requestFocus();
            }
        }
    }

    float MainEditorTab::drawExtraChrome(float topReserved)
    {
        return mToolbar.draw(topReserved);
    }

    void MainEditorTab::buildDefaultLayout(ImGuiID dockspaceId)
    {
        ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

        ImGuiID rightId = 0;
        ImGuiID leftId = 0;
        ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.25f, &rightId, &leftId);

        ImGuiID rightBottomId = 0;
        ImGuiID rightTopId = 0;
        ImGui::DockBuilderSplitNode(rightId, ImGuiDir_Down, 0.50f, &rightBottomId, &rightTopId);

        ImGuiID leftBottomId = 0;
        ImGuiID viewportId = 0;
        ImGui::DockBuilderSplitNode(leftId, ImGuiDir_Down, 0.30f, &leftBottomId, &viewportId);

        ImGui::DockBuilderDockWindow(mHierarchy->getLabel().c_str(), rightTopId);
        ImGui::DockBuilderDockWindow(mInspector->getLabel().c_str(), rightBottomId);
        ImGui::DockBuilderDockWindow(mSceneSettings->getLabel().c_str(), rightBottomId);

        ImGui::DockBuilderDockWindow(mSceneView->getLabel().c_str(), viewportId);
        ImGui::DockBuilderGetNode(viewportId)->LocalFlags |= ImGuiDockNodeFlags_HiddenTabBar;

        ImGui::DockBuilderDockWindow(mAssetBrowser->getLabel().c_str(), leftBottomId);
        ImGui::DockBuilderDockWindow(mLogWindow->getLabel().c_str(), leftBottomId);
    }

    void MainEditorTab::drawWindows()
    {
        for (EditorWindow* window : mWindows)
            window->draw();
    }

    void MainEditorTab::collectPrepareTextures(std::vector<TextureProxyHandle>& out)
    {
        for (EditorWindow* window : mWindows)
            window->collectPrepareTextures(out);
    }

    void MainEditorTab::onDeactivated()
    {
        for (EditorWindow* window : mWindows)
            window->notifyDeactivated();
    }
}
