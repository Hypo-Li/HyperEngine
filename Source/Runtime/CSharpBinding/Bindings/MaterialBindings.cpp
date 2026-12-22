#include "../ScriptBinding.h"

#include <Core/Common/LogSystem.h>
#include <Engine/Material/MaterialInstance.h>
#include <Engine/Material/MaterialTemplate.h>

namespace hyp::cs
{
    HString* resolveHStringForInput(uintptr_t handle) noexcept;

    static_assert(sizeof(float2) == 8 && sizeof(float3) == 12 && sizeof(float4) == 16,
        "Math types must match the layout of the managed float2, float3 and float4 structs.");

    namespace
    {
        template <typename T>
        uint8_t setParameterOverriddenValue(MaterialInstance& instance, int32_t index, T value)
        {
            return instance.setParameterOverriddenValue(static_cast<uint32_t>(index), MaterialParameterValue(value)) ? 1 : 0;
        }

        template <typename T>
        uint8_t getParameterEffectiveValue(MaterialInstance& instance, int32_t index, T& outValue)
        {
            const std::optional<MaterialParameterValue> value = instance.getParameterEffectiveValue(static_cast<uint32_t>(index));
            if (!value || value->getType() != material_parameter_type<T>::value)
                return 0;
            outValue = value->get<T>();
            return 1;
        }

        const ScriptBindingModule sMaterialTemplateBindings("MaterialTemplate", [](ScriptBindingBuilder& api)
        {
            api.method("GetParameterCount", [](MaterialTemplate& materialTemplate)
            {
                return static_cast<int32_t>(materialTemplate.getParameterCount());
            });

            api.method("GetParameterName", [](MaterialTemplate& materialTemplate, int32_t index)
            {
                const uint32_t unsignedIndex = static_cast<uint32_t>(index);
                return toScriptString(materialTemplate.getParameterName(unsignedIndex).toStringView());
            });

            api.method("GetParameterIndex", [](MaterialTemplate& materialTemplate, uintptr_t nameHandle) -> int32_t
            {
                HString* name = resolveHStringForInput(nameHandle);
                if (!name)
                    return static_cast<int32_t>(materialTemplate.getParameterCount());
                return static_cast<int32_t>(materialTemplate.getParameterIndex(*name));
            });

            api.method("GetBlendMode", [](MaterialTemplate& materialTemplate)
            {
                return static_cast<uint8_t>(materialTemplate.getBlendMode());
            });

            api.method("GetShadingModel", [](MaterialTemplate& materialTemplate)
            {
                return static_cast<uint8_t>(materialTemplate.getShadingModel());
            });

            api.method("IsDoubleSided", [](MaterialTemplate& materialTemplate) -> uint8_t
            {
                return materialTemplate.isDoubleSided() ? 1 : 0;
            });
        });

        const ScriptBindingModule sMaterialInstanceBindings("MaterialInstance", [](ScriptBindingBuilder& api)
        {
            api.method("GetTemplate", [](MaterialInstance& instance) { return toScriptHandle(instance.getTemplate()); });

            api.method("SetTemplate", [](MaterialInstance& instance, ObjectHandle templateHandle) -> uint8_t
            {
                MaterialTemplate* materialTemplate = ScriptTargetTraits<MaterialTemplate>::resolve(templateHandle);
                if (!materialTemplate)
                {
                    LOG_WARN("A material instance needs a valid material template");
                    return 0;
                }
                instance.setTemplate(materialTemplate);
                return 1;
            });

            api.method("IsParameterOverrideEnabled", [](MaterialInstance& instance, int32_t index) -> uint8_t
            {
                const MaterialInstance::ParameterOverride* parameterOverride = instance.getParameterOverride(static_cast<uint32_t>(index));
                return parameterOverride && parameterOverride->enabled ? 1 : 0;
            });

            api.method("SetParameterOverrideEnabled", [](MaterialInstance& instance, int32_t index, uint8_t enabled)
            {
                instance.setParameterOverrideEnabled(static_cast<uint32_t>(index), enabled != 0);
            });

            api.method("SetParameterOverriddenValueBool", [](MaterialInstance& instance, int32_t index, uint8_t value)
            {
                return setParameterOverriddenValue(instance, index, value != 0);
            });
            api.method("SetParameterOverriddenValueInt", [](MaterialInstance& instance, int32_t index, int32_t value)
            {
                return setParameterOverriddenValue(instance, index, static_cast<int>(value));
            });
            api.method("SetParameterOverriddenValueFloat", [](MaterialInstance& instance, int32_t index, float value)
            {
                return setParameterOverriddenValue(instance, index, value);
            });
            api.method("SetParameterOverriddenValueFloat2", [](MaterialInstance& instance, int32_t index, float2 value)
            {
                return setParameterOverriddenValue(instance, index, value);
            });
            api.method("SetParameterOverriddenValueFloat3", [](MaterialInstance& instance, int32_t index, float3 value)
            {
                return setParameterOverriddenValue(instance, index, value);
            });
            api.method("SetParameterOverriddenValueFloat4", [](MaterialInstance& instance, int32_t index, float4 value)
            {
                return setParameterOverriddenValue(instance, index, value);
            });

            api.method("GetParameterEffectiveValueBool", [](MaterialInstance& instance, int32_t index, uint8_t* outValue) -> uint8_t
            {
                bool value = false;
                if (!outValue || !getParameterEffectiveValue(instance, index, value))
                    return 0;
                *outValue = value ? 1 : 0;
                return 1;
            });
            api.method("GetParameterEffectiveValueInt", [](MaterialInstance& instance, int32_t index, int32_t* outValue) -> uint8_t
            {
                int value = 0;
                if (!outValue || !getParameterEffectiveValue(instance, index, value))
                    return 0;
                *outValue = static_cast<int32_t>(value);
                return 1;
            });
            api.method("GetParameterEffectiveValueFloat", [](MaterialInstance& instance, int32_t index, float* outValue) -> uint8_t
            {
                return outValue ? getParameterEffectiveValue(instance, index, *outValue) : 0;
            });
            api.method("GetParameterEffectiveValueFloat2", [](MaterialInstance& instance, int32_t index, float2* outValue) -> uint8_t
            {
                return outValue ? getParameterEffectiveValue(instance, index, *outValue) : 0;
            });
            api.method("GetParameterEffectiveValueFloat3", [](MaterialInstance& instance, int32_t index, float3* outValue) -> uint8_t
            {
                return outValue ? getParameterEffectiveValue(instance, index, *outValue) : 0;
            });
            api.method("GetParameterEffectiveValueFloat4", [](MaterialInstance& instance, int32_t index, float4* outValue) -> uint8_t
            {
                return outValue ? getParameterEffectiveValue(instance, index, *outValue) : 0;
            });
        });
    }
}
