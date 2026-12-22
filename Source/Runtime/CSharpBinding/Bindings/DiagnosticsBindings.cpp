#include "../ScriptBinding.h"

namespace hyp::cs
{
    namespace
    {
        const ScriptBindingModule sDiagnosticsBindings("Binding", [](ScriptBindingBuilder& api)
        {
            api.function("GetFailureSlot", []() -> void** { return ScriptBindingRegistry::get().getFailureSlot(); });
            api.function("GetFunctionName", [](void* function) -> const char* { return ScriptBindingRegistry::nameOf(function); });
        });
    }
}
