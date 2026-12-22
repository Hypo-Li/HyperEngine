#pragma once
#include <Core/Common/Api.h>

#include <Core/Common/HString.h>
#include <Core/Math/Vector.h>
#include <Core/Reflection/Reflection.h>

#include <cstdint>
#include <string>
#include <variant>

namespace hyp
{
    struct ScriptEnumValue
    {
        std::string memberName;

        bool operator==(const ScriptEnumValue&) const = default;
    };

    struct ScriptFieldValue
    {
        using Value = std::variant<
            bool,
            int32_t,
            float,
            double,
            std::string,
            float2,
            float3,
            float4,
            double3,
            ScriptEnumValue
        >;

        Value value;

        bool operator==(const ScriptFieldValue&) const = default;
    };

    struct ScriptFieldOverride
    {
        HString name;
        ScriptFieldValue value;

        bool operator==(const ScriptFieldOverride&) const = default;
    };

    template <> HYP_API Type* Reflection::createType<ScriptEnumValue>();
    template <> HYP_API Type* Reflection::createType<ScriptFieldValue>();
    template <> HYP_API Type* Reflection::createType<ScriptFieldOverride>();
}
