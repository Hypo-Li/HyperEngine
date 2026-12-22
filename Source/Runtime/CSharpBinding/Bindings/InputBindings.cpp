#include "../ScriptBinding.h"

#include <Engine/Context.h>
#include <Engine/Input/InputSystem.h>
#include <Engine/Input/PlayerInput.h>

#include <cstdint>

namespace hyp::cs
{
    HString* resolveHStringForInput(uintptr_t handle) noexcept;

    namespace
    {
        HString* resolveInputName(uintptr_t handle)
        {
            return resolveHStringForInput(handle);
        }
    }

    const ScriptBindingModule sInputBindings("Input", [](ScriptBindingBuilder& api)
    {
        api.function("GetActionState", [](uintptr_t name) -> uint8_t
        {
            HString* actionName = resolveInputName(name);
            if (!actionName)
                return static_cast<uint8_t>(InputActionState::None);
            return static_cast<uint8_t>(Context::get().getInputSystem().getPlayerInput().getActionState(*actionName));
        });

        api.function("GetActionHeldDuration", [](uintptr_t name) -> float
        {
            HString* actionName = resolveInputName(name);
            return actionName
                ? Context::get().getInputSystem().getPlayerInput().getActionHeldDuration(*actionName)
                : 0.0f;
        });

        api.function("GetAxis1D", [](uintptr_t name) -> float
        {
            HString* axisName = resolveInputName(name);
            return axisName
                ? Context::get().getInputSystem().getPlayerInput().getAxis1D(*axisName)
                : 0.0f;
        });

        api.function("GetAxis2D", [](uintptr_t name, float2* outValue) -> uint8_t
        {
            if (!outValue)
                return 0;

            HString* axisName = resolveInputName(name);
            *outValue = axisName
                ? Context::get().getInputSystem().getPlayerInput().getAxis2D(*axisName)
                : float2(0.0f);
            return 1;
        });
    });
}
