#include "ImGuiWidgets.h"
#include "IconsMaterialSymbols.h"
#include "ImGuiFrontend.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>

namespace hyp
{
    bool TextOnlyButton(const char* label)
    {
        ImVec2 pos = ImGui::GetCursorScreenPos();
        ImVec2 textSize = ImGui::CalcTextSize(label);
        bool clicked = ImGui::InvisibleButton(label, textSize);
        bool held = ImGui::IsItemActive();
        bool hovered = ImGui::IsItemHovered();
        ImU32 color = ImGui::GetColorU32(hovered ? ImVec4(1.0f, 1.0f, 1.0f, 1.0f) : ImVec4(0.7f, 0.7f, 0.7f, 1.0f));
        // 按下(IsItemActive, 鼠标左键还没松开)时文字往下挪 1px(按 DPI 缩放), 模拟物理
        // 按钮被摁下去的位移感, 不需要额外调颜色。
        ImVec2 drawPos = held ? ImVec2(pos.x, pos.y + 1.0f * ImGuiFrontend::getDpiScale()) : pos;
        ImGui::GetWindowDrawList()->AddText(drawPos, color, label);
        return clicked;
    }

    bool SearchInput(const char* strId, std::string& text, const char* hint, bool* outActive)
    {
        ImGui::PushID(strId);
        if (text.empty())
        {
            const bool changed = ImGui::InputTextWithHint("##input", hint, &text);
            if (outActive)
                *outActive = ImGui::IsItemActive();
            ImGui::PopID();
            return changed;
        }

        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 frameMin = ImGui::GetCursorScreenPos();
        const float totalWidth = ImGui::CalcItemWidth();
        const float frameHeight = ImGui::GetFrameHeight();
        const ImVec2 frameMax(frameMin.x + totalWidth, frameMin.y + frameHeight);

        const ImVec2 clearSize = ImGui::CalcTextSize(ICON_MS_CLOSE);
        const float clearAreaWidth = clearSize.x + style.FramePadding.x * 2.0f;
        const float inputWidth = std::max(1.0f, totalWidth - clearAreaWidth);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->ChannelsSplit(2);
        drawList->ChannelsSetCurrent(1);

        ImGui::SetNextItemWidth(inputWidth);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        bool changed = ImGui::InputTextWithHint("##input", hint, &text);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);

        const ImGuiID inputId = ImGui::GetItemID();
        const bool inputActive = ImGui::IsItemActive();

        ImGui::SetCursorScreenPos(ImVec2(frameMax.x - clearSize.x - style.FramePadding.x, frameMin.y + style.FramePadding.y));
        if (TextOnlyButton(ICON_MS_CLOSE))
        {
            text.clear();
            changed = true;
        }
        ImGui::PopID();

        drawList->ChannelsSetCurrent(0);
        // 直接复用 ImGui InputTextEx 同款的 RenderNavCursor + RenderFrame, 保证外框与聚焦框和原生一致
        ImGui::RenderNavCursor(ImRect(frameMin, frameMax), inputId);
        ImGui::RenderFrame(frameMin, frameMax, ImGui::GetColorU32(ImGuiCol_FrameBg), true, style.FrameRounding);
        drawList->ChannelsMerge();

        ImGui::SetCursorScreenPos(frameMin);
        ImGui::Dummy(ImVec2(totalWidth, frameHeight));

        if (outActive)
            *outActive = inputActive;
        return changed;
    }
}
