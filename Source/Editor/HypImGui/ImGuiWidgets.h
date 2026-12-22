#pragma once
#include <imgui.h>

#include <string>

namespace hyp
{
    // ImGui 默认的 IndentSpacing(21px)对着层级这种可能嵌套好几层的树来说偏宽, 缩进几层之后名字
    // 就被挤到很靠右了。只在树绘制期间局部覆盖, 不改全局 style, 避免影响其它地方的缩进。
    // 96 DPI 下的设计基准值, 用到的地方要乘 ImGuiFrontend::getDpiScale()。
    inline constexpr float kTreeIndentSpacingBase = 12.0f;

    // 图标字体烘焙到 24px(见 ImGuiFrontend.cpp), 比正文的 16px 基准字体高——MergeMode 不会把这个
    // ImFont 的行高跟着改大(图标字形借用正文字体自己的行高空间画), 默认行高按普通文本算的话图标会
    // 被上下裁切。行高单独给够图标的空间, 96 DPI 下的设计基准值。
    inline constexpr float kTreeRowHeightBase = 20.0f;

    // 兜底的小控件集合: 体量小、逻辑量不足以单独开一对 .h/.cpp、又跟其它 HypImGui 文件的
    // 主题(AssetCombo/ClassCombo/PropertyWidgets 这些)对不上号的一次性工具控件放这里,
    // 不要为了一个几行代码的控件专门新建文件。

    // 没有背景高亮的纯文字/图标按钮: 平时是稍暗一点的白, hover 时变亮白。用
    // InvisibleButton 占位取交互(什么都不画), 拿到 hover 结果之后自己用 AddText() 把
    // 文字画上去, 不走 ImGuiCol_Button/Hovered/Active 这套背景色机制, 也就没有任何底色。
    // label 直接当 InvisibleButton 的 str_id 用, 调用方要保证在当前 ID 作用域内唯一
    // (跟 ImGui::Button(label) 对 ID 的要求一致)。
    bool TextOnlyButton(const char* label);

    // 带清空按钮的搜索输入框: 文本非空时在框内最右侧显示叉号, 点击清空并返回 true。
    // 宽度跟随调用方在此之前设置的 ImGui::SetNextItemWidth(); 若外层需要判断输入焦点,
    // 通过 outActive 获取(内部组合控件会重置 LastItem)。
    bool SearchInput(const char* strId, std::string& text, const char* hint = "Search...", bool* outActive = nullptr);
}
