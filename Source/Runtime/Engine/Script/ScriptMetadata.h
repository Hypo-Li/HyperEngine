#pragma once
#include <Core/Common/Api.h>

#include <Core/Common/HString.h>
#include <Core/Reflection/Reflection.h>

#include <string>
#include <vector>

namespace hyp
{
    enum class ScriptTypeKind : uint8_t
    {
        Entity_Script,
        Enumeration,
    };

    struct ScriptFieldInfo
    {
        HString name;
        HString typeName;
        // 空表示初始化器不是编译期常量
        std::string defaultValue;

        bool operator==(const ScriptFieldInfo&) const = default;
    };

    struct ScriptTypeInfo
    {
        HString fullName;
        ScriptTypeKind kind = ScriptTypeKind::Entity_Script;
        HString baseTypeName;
        bool isAbstract = false;
        std::vector<ScriptFieldInfo> fields;
        std::vector<HString> enumMembers;

        bool operator==(const ScriptTypeInfo&) const = default;
    };

    template <> HYP_API Type* Reflection::createType<ScriptTypeKind>();
    template <> HYP_API Type* Reflection::createType<ScriptFieldInfo>();
    template <> HYP_API Type* Reflection::createType<ScriptTypeInfo>();
}
