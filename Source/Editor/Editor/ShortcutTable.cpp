#include "ShortcutTable.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cassert>

namespace hyp::ed
{
    void ShortcutTable::bind(std::string_view name, ImGuiKeyChord chord, std::function<void()> action)
    {
        assert(std::none_of(mBindings.begin(), mBindings.end(),
            [&](const Binding& binding) { return binding.name == name || binding.chord == chord; }));

        mBindings.push_back({ std::string(name), chord, std::string(), std::move(action) });
    }

    void ShortcutTable::update()
    {
        update({});
    }

    void ShortcutTable::update(const std::function<bool(std::string_view)>& handler)
    {
        const ImGuiInputFlags flags = mRoute == Route::Global ? ImGuiInputFlags_RouteGlobal : ImGuiInputFlags_RouteFocused;
        for (const Binding& binding : mBindings)
        {
            if (ImGui::Shortcut(binding.chord, flags) && (!handler || !handler(binding.name)))
                binding.action();
        }
    }

    void ShortcutTable::invoke(std::string_view name) const
    {
        auto it = std::find_if(mBindings.begin(), mBindings.end(), [&](const Binding& binding) { return binding.name == name; });
        assert(it != mBindings.end());
        it->action();
    }

    const char* ShortcutTable::getLabel(std::string_view name) const
    {
        auto it = std::find_if(mBindings.begin(), mBindings.end(), [&](const Binding& binding) { return binding.name == name; });
        if (it == mBindings.end())
            return "";

        if (it->label.empty())
            it->label = ImGui::GetKeyChordName(it->chord);
        return it->label.c_str();
    }
}
