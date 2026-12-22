#include "../ScriptBinding.h"

#include <Engine/Framework/Transform.h>

namespace hyp::cs
{
    HString* resolveHStringForInput(uintptr_t handle) noexcept;

    static_assert(sizeof(double3) == 24 && sizeof(float3) == 12 && sizeof(Quaternion) == 16,
        "Math types must match the layout of the managed double3, float3 and Quaternion structs.");

    namespace
    {
        const ScriptBindingModule sTransformBindings("Transform", [](ScriptBindingBuilder& api)
        {
            api.method("GetLocalPosition", [](Transform& transform) { return transform.getLocalPosition(); });
            api.method("SetLocalPosition", [](Transform& transform, double3 value) { transform.setLocalPosition(value); });
            api.method("GetWorldPosition", [](Transform& transform) { return transform.getWorldPosition(); });
            api.method("SetWorldPosition", [](Transform& transform, double3 value) { transform.setWorldPosition(value); });

            api.method("GetLocalRotation", [](Transform& transform) { return transform.getLocalRotation(); });
            api.method("SetLocalRotation", [](Transform& transform, Quaternion value) { transform.setLocalRotation(value); });
            api.method("GetWorldRotation", [](Transform& transform) { return transform.getWorldRotation(); });
            api.method("SetWorldRotation", [](Transform& transform, Quaternion value) { transform.setWorldRotation(value); });

            api.method("GetLocalScale", [](Transform& transform) { return transform.getLocalScale(); });
            api.method("SetLocalScale", [](Transform& transform, float3 value) { transform.setLocalScale(value); });
            api.method("GetWorldScale", [](Transform& transform) { return transform.getWorldScale(); });
            api.method("SetWorldScale", [](Transform& transform, float3 value) { transform.setWorldScale(value); });

            api.method("SetSocketName", [](Transform& transform, uintptr_t nameHandle) -> uint8_t
            {
                HString* name = resolveHStringForInput(nameHandle);
                if (!name)
                    return 0;
                transform.setSocketName(*name);
                return 1;
            });
        });
    }
}
