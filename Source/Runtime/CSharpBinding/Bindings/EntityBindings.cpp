#include "../ScriptBinding.h"

#include <Core/Common/LogSystem.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>

namespace hyp::cs
{
    HString* resolveHStringForInput(uintptr_t handle) noexcept;

    namespace
    {
        const ScriptBindingModule sEntityBindings("Entity", [](ScriptBindingBuilder& api)
        {
            api.method("GetTransform", [](Entity& entity) { return toScriptHandle(&entity.getTransform()); });
            api.method("GetScene", [](Entity& entity) { return toScriptHandle(entity.getScene()); });
            api.method("GetChildCount", [](Entity& entity) { return static_cast<int32_t>(entity.getChildCount()); });
            api.method("GetChild", [](Entity& entity, int32_t index)
            {
                return toScriptHandle(index >= 0 && static_cast<size_t>(index) < entity.getChildCount()
                    ? entity.getChild(static_cast<size_t>(index)) : nullptr);
            });

            api.method("GetName", [](Entity& entity) { return toScriptString(entity.getName().toStringView()); });
            api.method("SetName", [](Entity& entity, uintptr_t nameHandle)
            {
                HString* name = resolveHStringForInput(nameHandle);
                if (name)
                    entity.setName(*name);
            });

            api.method("RemoveComponent", [](Entity& entity, ObjectHandle handle) -> uint8_t
            {
                Component* component = ScriptTargetTraits<Component>::resolve(handle);
                return component && entity.removeComponent(component) ? 1 : 0;
            });
            api.method("GetComponent", [](Entity& entity, Class* clazz)
            {
                return toScriptHandle(clazz ? entity.getComponent(clazz) : nullptr);
            });
            api.method("AddComponent", [](Entity& entity, Class* clazz)
            {
                if (!clazz || clazz->isAbstract() || !clazz->isDerivedFrom(Component::staticClass()))
                {
                    LOG_WARN("Cannot add a component of a class that is null, abstract, or not a Component");
                    return ObjectHandle{};
                }
                return toScriptHandle(entity.addComponent(clazz));
            });
        });
    }
}
