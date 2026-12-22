#include "ScriptFieldValue.h"

namespace hyp
{
    template <> Type* Reflection::createType<ScriptEnumValue>()
    {
        auto s = new TStructure<ScriptEnumValue>("ScriptEnumValue");
        s->addProperty("Member Name", &ScriptEnumValue::memberName);
        return s;
    }

    template <> Type* Reflection::createType<ScriptFieldValue>()
    {
        auto s = new TStructure<ScriptFieldValue>("ScriptFieldValue");
        s->addProperty("Value", &ScriptFieldValue::value);
        return s;
    }

    template <> Type* Reflection::createType<ScriptFieldOverride>()
    {
        auto s = new TStructure<ScriptFieldOverride>("ScriptFieldOverride");
        s->addProperty("Name", &ScriptFieldOverride::name);
        s->addProperty("Value", &ScriptFieldOverride::value);
        return s;
    }
}
