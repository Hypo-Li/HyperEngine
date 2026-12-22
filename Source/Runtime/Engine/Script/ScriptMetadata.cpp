#include "ScriptMetadata.h"

namespace hyp
{
    template <> Type* Reflection::createType<ScriptTypeKind>()
    {
        auto e = new TEnumeration<ScriptTypeKind>("ScriptTypeKind");
        e->addValue("Entity Script", ScriptTypeKind::Entity_Script);
        e->addValue("Enumeration", ScriptTypeKind::Enumeration);
        return e;
    }

    template <> Type* Reflection::createType<ScriptFieldInfo>()
    {
        auto s = new TStructure<ScriptFieldInfo>("ScriptFieldInfo");
        s->addProperty("Name", &ScriptFieldInfo::name);
        s->addProperty("Type Name", &ScriptFieldInfo::typeName);
        s->addProperty("Default Value", &ScriptFieldInfo::defaultValue);
        return s;
    }

    template <> Type* Reflection::createType<ScriptTypeInfo>()
    {
        auto s = new TStructure<ScriptTypeInfo>("ScriptTypeInfo");
        s->addProperty("Full Name", &ScriptTypeInfo::fullName);
        s->addProperty("Kind", &ScriptTypeInfo::kind);
        s->addProperty("Base Type Name", &ScriptTypeInfo::baseTypeName);
        s->addProperty("Is Abstract", &ScriptTypeInfo::isAbstract);
        s->addProperty("Fields", &ScriptTypeInfo::fields);
        s->addProperty("Enum Members", &ScriptTypeInfo::enumMembers);
        return s;
    }
}
