#include "EditorMenuBar.h"
#include "EditorTabManager.h"
#include "MainEditor/MainEditorTab.h"
#include "ShortcutTable.h"
#include <imgui.h>

namespace hyp::ed
{
    EditorMenuBar::EditorMenuBar(EditorTabManager& tabManager, ShortcutTable& globalShortcuts) :
        mTabManager(tabManager),
        mGlobalShortcuts(globalShortcuts)
    {
    }

    void EditorMenuBar::drawMenus()
    {
        if (ImGui::BeginMenu("File"))
        {
            drawFileMenu();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window"))
        {
            drawWindowMenu();
            ImGui::EndMenu();
        }
    }

    void EditorMenuBar::drawFileMenu()
    {
        if (ImGui::MenuItem("Save Current Asset", mGlobalShortcuts.getLabel(kShortcutSaveCurrentAsset)))
            mGlobalShortcuts.invoke(kShortcutSaveCurrentAsset);
        if (ImGui::MenuItem("Save All", mGlobalShortcuts.getLabel(kShortcutSaveAll)))
            mGlobalShortcuts.invoke(kShortcutSaveAll);
    }

    void EditorMenuBar::drawWindowMenu()
    {
        mTabManager.getMainTab().drawWindowMenu();
    }
}
