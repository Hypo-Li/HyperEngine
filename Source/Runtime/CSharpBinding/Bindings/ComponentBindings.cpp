#include "../ScriptBinding.h"

#include <Engine/Framework/Component.h>
#include <Engine/Framework/Entity.h>

namespace hyp::cs
{
    namespace
    {
        const ScriptBindingModule sComponentBindings("Component", [](ScriptBindingBuilder& api)
        {
            api.method("GetEntity", [](Component& component) { return toScriptHandle(component.getEntity()); });
        });
    }
}
