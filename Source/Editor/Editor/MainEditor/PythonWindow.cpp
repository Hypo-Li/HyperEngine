#if HYP_WITH_PYTHON

#include "PythonWindow.h"

#include <Engine/Engine.h>
#include <Engine/Framework/Scene.h>

#include <HypImGui/IconsMaterialSymbols.h>

#include <imgui.h>
#include <imgui_stdlib.h>

namespace hyp::ed
{
    PythonWindow::PythonWindow(Engine& engine, py::PythonHost& host) :
        EditorWindow("Python", "Python"),
        mEngine(engine),
        mHost(host),
        mCode("scene = hyp.context.scene\nprint(len(scene.entities), 'entities')\n")
    {
        setIcon(ICON_MS_TERMINAL);
    }

    void PythonWindow::onDraw()
    {
        const Scene* scene = mEngine.getScene();
        const bool canRun = scene && scene->getPlayState() == PlayState::Stopped;

        ImGui::BeginDisabled(!canRun);
        if (ImGui::Button("Run"))
            mStatus = mHost.run(mCode) ? "Succeeded." : "Failed, see the Log window.";
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (!canRun)
            ImGui::TextDisabled("Scripts only run while the scene is stopped.");
        else
            ImGui::TextUnformatted(mStatus.c_str());

        ImGui::InputTextMultiline("##PythonCode", &mCode, ImVec2(-1.0f, -1.0f), ImGuiInputTextFlags_AllowTabInput);
    }
}

#endif
