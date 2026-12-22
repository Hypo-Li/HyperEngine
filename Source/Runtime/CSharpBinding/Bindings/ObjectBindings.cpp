#include "../ScriptBinding.h"

#include <Core/Reflection/Reflection.h>

namespace hyp::cs
{
    namespace
    {
        const ScriptBindingModule sObjectBindings("Object", [](ScriptBindingBuilder& api)
        {
            // A stale handle never reaches this lambda; the method thunk returns 0 for it instead.
            api.probe("IsValid", [](Object&) -> uint8_t { return 1; });
            api.probe("IsA", [](Object& object, Class* clazz) -> uint8_t
            {
                return clazz && object.getClass()->isDerivedFrom(clazz);
            });
            api.method("GetGuid", [](Object& object) { return object.getGuid(); });
        });

        const ScriptBindingModule sClassBindings("Class", [](ScriptBindingBuilder& api)
        {
            api.function("Find", [](const char* name) -> Class* { return Reflection::getClass(HString(name)); });
        });
    }
}
