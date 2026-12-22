#pragma once
#include <imgui.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace hyp::ed
{
    class ShortcutTable
    {
    public:
        // Focused 的表只在所属窗口聚焦时命中, 必须在该窗口的 onDraw() 里调用 update()。
        enum class Route
        {
            Global,
            Focused
        };

        explicit ShortcutTable(Route route) noexcept :
            mRoute(route)
        {
        }

        void bind(std::string_view name, ImGuiKeyChord chord, std::function<void()> action);

        void update();
        void update(const std::function<bool(std::string_view)>& handler);

        void invoke(std::string_view name) const;

        const char* getLabel(std::string_view name) const;

    private:
        struct Binding
        {
            std::string name;
            ImGuiKeyChord chord;
            // GetKeyChordName 需要 ImGui 上下文, 而绑定发生在上下文创建之前, 所以首次 getLabel() 时才填。
            mutable std::string label;
            std::function<void()> action;
        };

        Route mRoute;
        std::vector<Binding> mBindings;
    };
}
