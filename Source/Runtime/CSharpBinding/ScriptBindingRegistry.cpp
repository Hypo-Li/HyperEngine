#include "ScriptBindingRegistry.h"

#include <cassert>
#include <utility>

namespace hyp::cs
{
    ScriptBindingRegistry& ScriptBindingRegistry::get() noexcept
    {
        static ScriptBindingRegistry registry;
        return registry;
    }

    void* ScriptBindingRegistry::resolve(const char* name) noexcept
    {
        const ScriptBindingRegistry& registry = get();
        const auto it = registry.mFunctions.find(name);
        return it != registry.mFunctions.end() ? it->second : nullptr;
    }

    const char* ScriptBindingRegistry::nameOf(void* function) noexcept
    {
        for (const auto& [name, registered] : get().mFunctions)
        {
            if (registered == function)
                return name.c_str();
        }
        return "<unknown>";
    }

    void ScriptBindingRegistry::add(std::string name, void* function)
    {
        [[maybe_unused]] const bool inserted = mFunctions.emplace(std::move(name), function).second;
        assert(inserted && "Script binding registered twice");
    }
}
