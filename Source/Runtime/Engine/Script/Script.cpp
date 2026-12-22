#include "Script.h"

#include <algorithm>

namespace hyp
{
    REGISTER_CLASS(Script)

    HString Script::findDefaultTypeName(ScriptTypeKind kind) const noexcept
    {
        HString result;
        for (const ScriptTypeInfo& type : mTypes)
        {
            if (type.kind != kind || type.isAbstract)
                continue;
            if (!result.empty())
                return {};
            result = type.fullName;
        }
        return result;
    }

    std::vector<const ScriptFieldInfo*> Script::collectFields(HString typeName) const
    {
        std::vector<const ScriptTypeInfo*> chain;
        for (HString name = typeName; !name.empty() && chain.size() <= mTypes.size();)
        {
            const auto it = std::find_if(mTypes.begin(), mTypes.end(),
                [name](const ScriptTypeInfo& type) { return type.fullName == name; });
            if (it == mTypes.end())
                break;
            chain.push_back(&*it);
            name = it->baseTypeName;
        }

        std::vector<const ScriptFieldInfo*> fields;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        {
            for (const ScriptFieldInfo& field : (*it)->fields)
                fields.push_back(&field);
        }
        return fields;
    }

    template <> Type* Reflection::createType<Script>()
    {
        auto c = new TClass<Script, Object>("Script");
        c->addProperty("Source", &Script::mSource);
        c->addProperty("AssemblyName", &Script::mAssemblyName);
        c->addProperty("References", &Script::mReferences);
        c->addProperty("Types", &Script::mTypes);
        return c;
    }
}
