#include "ImGuiFilterableCombo.h"
#include "ImGuiWidgets.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <string>
#include <string_view>

namespace hyp
{
    namespace
    {
        // 同一时刻只可能有一个 Combo 的 popup 是打开的, 每次展开时清空, 所以一份全局搜索串就够
        std::string gFilterText;
        bool gComboActive = false;
        bool gComboAppearing = false;
        int gHighlightIndex = -1;
        int gItemCursor = 0;
        int gPrevItemCount = 0;
        bool gConfirmPending = false;
        bool gScrollToHighlight = false;

        float calcMaxListHeight(ImGuiComboFlags flags)
        {
            int itemCount = 8;
            if (flags & ImGuiComboFlags_HeightSmall)
                itemCount = 4;
            else if (flags & ImGuiComboFlags_HeightLarge)
                itemCount = 20;
            else if (flags & ImGuiComboFlags_HeightLargest)
                return FLT_MAX;
            return ImGui::GetTextLineHeightWithSpacing() * itemCount - ImGui::GetStyle().ItemSpacing.y;
        }

        bool containsCaseInsensitive(std::string_view haystack, std::string_view needle)
        {
            if (needle.empty())
                return true;
            auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
            return it != haystack.end();
        }
    }

    namespace
    {
        // 对 ImGui 内部实现的全部依赖都集中在这个函数(只用到 imgui_internal.h 的 BeginComboPopup)。
        // 按钮部分用公开 API 复刻 ImGui::BeginCombo 的外观, 弹窗则用 popupAnchorMinX 把避让矩形
        // 向左扩展: 弹窗宽度取自避让矩形, 四个展开方向算出的横坐标就都一致。
        // strId 必须是 "##" 开头的隐藏标签。
        bool beginAnchoredCombo(const char* strId, const char* previewValue, ImGuiComboFlags flags, float popupAnchorMinX)
        {
            const ImGuiStyle& style = ImGui::GetStyle();
            const float frameHeight = ImGui::GetFrameHeight();

            const bool pressed = ImGui::InvisibleButton(strId, ImVec2(ImGui::CalcItemWidth(), frameHeight));
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 boxMin = ImGui::GetItemRectMin();
            const ImVec2 boxMax = ImGui::GetItemRectMax();

            ImGui::PushID(strId);
            const char* popupName = "##FilterableComboPopup";
            const ImGuiID popupId = ImGui::GetID(popupName);
            bool open = ImGui::IsPopupOpen(popupName);
            if (pressed && !open)
            {
                ImGui::OpenPopup(popupId);
                open = true;
            }
            ImGui::PopID();

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const float arrowWidth = frameHeight;
            const float valueMaxX = std::max(boxMin.x, boxMax.x - arrowWidth);
            drawList->AddRectFilled(boxMin, ImVec2(valueMaxX, boxMax.y), ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), style.FrameRounding, ImDrawFlags_RoundCornersLeft);
            drawList->AddRectFilled(ImVec2(valueMaxX, boxMin.y), boxMax, ImGui::GetColorU32((open || hovered) ? ImGuiCol_ButtonHovered : ImGuiCol_Button), style.FrameRounding, ImDrawFlags_RoundCornersRight);

            const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
            const float arrowSize = ImGui::GetFontSize();
            const float arrowRadius = arrowSize * 0.40f;
            const ImVec2 arrowCenter(valueMaxX + style.FramePadding.y + arrowSize * 0.5f, boxMin.y + style.FramePadding.y + arrowSize * 0.5f);
            drawList->AddTriangleFilled(
                ImVec2(arrowCenter.x, arrowCenter.y + arrowRadius * 0.75f),
                ImVec2(arrowCenter.x - arrowRadius * 0.866f, arrowCenter.y - arrowRadius * 0.75f),
                ImVec2(arrowCenter.x + arrowRadius * 0.866f, arrowCenter.y - arrowRadius * 0.75f),
                textColor);

            if (previewValue)
            {
                drawList->PushClipRect(boxMin, ImVec2(valueMaxX, boxMax.y), true);
                drawList->AddText(ImVec2(boxMin.x + style.FramePadding.x, boxMin.y + style.FramePadding.y), textColor, previewValue);
                drawList->PopClipRect();
            }

            if (style.FrameBorderSize > 0.0f)
                drawList->AddRect(boxMin, boxMax, ImGui::GetColorU32(ImGuiCol_Border), style.FrameRounding, 0, style.FrameBorderSize);
            if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible)
                drawList->AddRect(boxMin, boxMax, ImGui::GetColorU32(ImGuiCol_NavCursor), style.FrameRounding, 0, 2.0f);

            if (!open)
                return false;

            // 弹窗自己不限高, 高度上限交给列表子窗口
            ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, FLT_MAX));
            const ImRect avoidRect(ImVec2(std::min(popupAnchorMinX, boxMin.x), boxMin.y), boxMax);
            return ImGui::BeginComboPopup(popupId, avoidRect, flags);
        }
    }

    bool BeginFilterableCombo(const char* strId, const char* previewValue, ImGuiComboFlags flags, float popupAnchorMinX)
    {
        if (!beginAnchoredCombo(strId, previewValue, flags, popupAnchorMinX))
            return false;

        gComboActive = true;
        gComboAppearing = ImGui::IsWindowAppearing();
        gItemCursor = 0;

        // Popup 刚展开的第一帧就抢焦点, 不用每次都先点一下搜索框才能打字
        if (gComboAppearing)
        {
            gFilterText.clear();
            gHighlightIndex = -1;
            gPrevItemCount = 0;
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1.0f);
        bool searchActive = false;
        const bool filterChanged = SearchInput("##FilterableComboSearch", gFilterText, "Search...", &searchActive);
        ImGui::Separator();

        if (filterChanged)
            gHighlightIndex = 0;

        if (searchActive)
        {
            ImGui::GetCurrentContext()->ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Up) | (1 << ImGuiDir_Down);

            int step = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
                step -= 1;
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
                step += 1;
            if (step != 0 && gPrevItemCount > 0)
            {
                if (gHighlightIndex < 0)
                    gHighlightIndex = step > 0 ? 0 : gPrevItemCount - 1;
                else
                    gHighlightIndex = (gHighlightIndex + step + gPrevItemCount) % gPrevItemCount;
                gScrollToHighlight = true;
            }
        }

        // 回车会让单行输入框当帧失活, 所以不能放进 searchActive 里判断
        gConfirmPending = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);

        // 搜索框固定在弹窗里, 只有候选项在子窗口里滚动
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, calcMaxListHeight(flags)));
        ImGui::BeginChild("##FilterableComboList", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);

        // ImGui 按深度复用弹窗窗口, 所有下拉框共用这个列表子窗口, 滚动位置会从上一个展开的下拉框带过来
        if (gComboAppearing)
            ImGui::SetScrollY(0.0f);

        return true;
    }

    bool PassesFilterableComboFilter(const char* label)
    {
        if (!gComboActive || gFilterText.empty())
            return true;
        return containsCaseInsensitive(label, gFilterText);
    }

    int ReserveFilterableComboItems(int count)
    {
        const int firstIndex = gItemCursor;
        gItemCursor += count;
        return firstIndex;
    }

    int GetFilterableComboHighlightedIndex()
    {
        return gHighlightIndex;
    }

    bool FilterableComboSelectable(int index, const char* label, bool selected, const ImVec2& size, ImGuiSelectableFlags flags)
    {
        if (gComboAppearing && selected && gHighlightIndex < 0)
            gHighlightIndex = index;

        const bool highlighted = index == gHighlightIndex;
        const bool confirmed = highlighted && gConfirmPending;

        const bool clicked = ImGui::Selectable(label, selected, highlighted ? (flags | ImGuiSelectableFlags_Highlight) : flags, size);

        if (gComboAppearing && selected)
            ImGui::SetScrollHereY(0.5f);
        if (highlighted && gScrollToHighlight)
        {
            ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
            gScrollToHighlight = false;
        }
        const ImVec2 mouseDelta = ImGui::GetIO().MouseDelta;
        if (ImGui::IsItemHovered() && (mouseDelta.x != 0.0f || mouseDelta.y != 0.0f))
            gHighlightIndex = index;

        if (confirmed)
            gConfirmPending = false;
        const bool chosen = clicked || confirmed;
        // Selectable 的自动关闭只认当前窗口是 Popup, 子窗口里的项要自己关
        if (chosen && !(flags & ImGuiSelectableFlags_NoAutoClosePopups))
            ImGui::CloseCurrentPopup();
        return chosen;
    }

    bool FilterableComboItem(const char* label, bool selected, ImGuiSelectableFlags flags)
    {
        if (!PassesFilterableComboFilter(label))
            return false;

        return FilterableComboSelectable(gItemCursor++, label, selected, ImVec2(0.0f, 0.0f), flags);
    }

    void EndFilterableCombo()
    {
        gPrevItemCount = gItemCursor;
        gConfirmPending = false;
        gScrollToHighlight = false;
        gComboActive = false;
        ImGui::EndChild();
        ImGui::EndCombo();
    }
}
