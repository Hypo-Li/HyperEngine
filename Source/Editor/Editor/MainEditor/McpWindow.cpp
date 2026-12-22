#if HYP_WITH_PYTHON
#include "McpWindow.h"

#include <HypImGui/IconsMaterialSymbols.h>
#include <McpServer/McpServer.h>

#include <imgui.h>
#include <imgui_stdlib.h>

namespace hyp::ed
{
    McpWindow::McpWindow(McpServer& server) : EditorWindow("MCP Server", "MCP Server"), mMcpServer(server)
    {
        setIcon(ICON_MS_HUB);
    }

    void McpWindow::onDraw()
    {
        McpServer& server = mMcpServer;
        if (!mInitialized)
        {
            mAddress = server.getAddress();
            mPort = server.getPort();
            mInitialized = true;
        }

        const bool running = server.isRunning();
        ImGui::Text("Status: %s", running ? "Running" : "Stopped");
        ImGui::BeginDisabled(running);
        ImGui::InputText("Address", &mAddress);
        ImGui::InputInt("Port", &mPort);
        ImGui::EndDisabled();
        ImGui::TextDisabled("Local connections only (127.0.0.1 or localhost).");

        if (running)
        {
            if (ImGui::Button("Stop"))
                server.stop();
        }
        else if (ImGui::Button("Start"))
            server.start(mAddress, mPort);

        if (server.isRunning())
        {
            const std::string url = "http://" + server.getAddress() + ":" + std::to_string(server.getPort()) + "/mcp";
            ImGui::TextWrapped("%s", url.c_str());
            ImGui::SameLine();
            if (ImGui::Button("Copy"))
                ImGui::SetClipboardText(url.c_str());
        }
        if (!server.getError().empty())
            ImGui::TextWrapped("%s", server.getError().c_str());
    }
}
#endif
