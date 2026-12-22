#pragma once
#include <imgui.h>

namespace hyp
{
    // 通用的"带搜索框过滤"下拉框构件——ClassCombo/AssetCombo/EnumCombo 候选项一多(继承树很深、
    // 资产/枚举值几十个)光靠滚动会很难用, 都基于这个来实现, 不用各自维护一份搜索缓冲区。
    // 搜索文本由这个构件自己持有, 每次展开时清空, 调用方不需要自己声明成员变量。
    //
    // 用法(仿 ImGui::BeginCombo/EndCombo 的两段式):
    //   if (BeginFilterableCombo("##Foo", previewLabel))
    //   {
    //       for (...)
    //           if (FilterableComboItem(itemLabel, isSelected)) { ... }
    //       EndFilterableCombo();
    //   }
    // strId 必须是 "##" 开头的隐藏标签。popupAnchorMinX 是弹窗左边缘的屏幕 X, 小于下拉框自身
    // 左边缘时弹窗向左扩展到那里(右边缘仍对齐下拉框), 默认弹窗与下拉框等宽。
    bool BeginFilterableCombo(const char* strId, const char* previewValue, ImGuiComboFlags flags = 0, float popupAnchorMinX = FLT_MAX);

    // label 是否匹配当前搜索框内容(大小写不敏感的子串匹配)——FilterableComboItem 内部就是
    // 用这个判断要不要画这一项。只有当某一项需要画得比"纯文字 Selectable"更复杂(比如 AssetCombo
    // 要在文字前面加一个图标)、没法直接调用 FilterableComboItem 时, 才需要自己调这个先判断
    // 要不要跳过。
    bool PassesFilterableComboFilter(const char* label);

    // 候选项的键盘高亮由构件自己管理: 搜索框始终持有输入焦点, 上下键在全部候选项上循环移动高亮,
    // 回车选中高亮项。FilterableComboItem 按提交顺序自动给候选项编号, 不需要调用方做任何事。
    bool FilterableComboItem(const char* label, bool selected = false, ImGuiSelectableFlags flags = 0);

    // 以下三个只给"自己画行且只提交可见行(ImGuiListClipper)"的调用方用。
    // 声明接下来有 count 个候选项(含未提交的), 返回第一项的下标。
    int ReserveFilterableComboItems(int count);

    // 带高亮、悬停跟随、滚动和回车确认的 Selectable, index 是该项在候选项里的真实下标;
    // 返回 true 表示这一项被选中(点击或回车), 且已关闭弹窗(除非 flags 含 NoAutoClosePopups)。
    bool FilterableComboSelectable(int index, const char* label, bool selected, const ImVec2& size = ImVec2(0.0f, 0.0f), ImGuiSelectableFlags flags = 0);

    // 当前高亮项的下标, 没有高亮时为 -1; clipper 需要强制提交这一项才能把它滚进视野。
    int GetFilterableComboHighlightedIndex();

    void EndFilterableCombo();
}
