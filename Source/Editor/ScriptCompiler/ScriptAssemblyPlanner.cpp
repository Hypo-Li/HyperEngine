#include "ScriptAssemblyPlanner.h"

#include <algorithm>
#include <functional>
#include <map>

namespace hyp
{
    namespace
    {
        std::string toString(HString value)
        {
            return std::string(value.toStringView());
        }

        void combineText(uint128_t& key, std::string_view text)
        {
            Hash::combine(key, Hash::compute(text, Hash::Algorithm128::xxHash));
        }
    }

    ScriptAssemblyPlanResult ScriptAssemblyPlanner::plan(
        const std::vector<ScriptCompilerSource>& sources)
    {
        ScriptAssemblyPlanResult result;
        std::map<std::string, ScriptAssemblyPlan> groups;
        for (const ScriptCompilerSource& source : sources)
        {
            const std::string assemblyName = source.assemblyName.empty()
                ? "Game" : toString(source.assemblyName);
            if (assemblyName.empty())
            {
                result.error = "Script assembly name cannot be empty.";
                return result;
            }

            ScriptAssemblyPlan& group = groups[assemblyName];
            group.name = HString(assemblyName);
            group.scripts.push_back(source);
            for (HString reference : source.references)
            {
                if (!reference.empty())
                    group.references.push_back(reference);
            }
        }

        for (auto& [name, group] : groups)
        {
            std::sort(group.scripts.begin(), group.scripts.end(),
                [](const ScriptCompilerSource& left, const ScriptCompilerSource& right)
                {
                    return left.path < right.path;
                });
            std::sort(group.references.begin(), group.references.end(),
                [](HString left, HString right) { return toString(left) < toString(right); });
            group.references.erase(std::unique(group.references.begin(), group.references.end(),
                [](HString left, HString right) { return left == right; }), group.references.end());

            uint128_t key = Hash::compute("HyperEngine.ScriptAssembly.v1",
                Hash::Algorithm128::xxHash);
            combineText(key, name);
            for (const ScriptCompilerSource& script : group.scripts)
            {
                combineText(key, script.path);
                combineText(key, script.source);
            }
            for (HString reference : group.references)
                combineText(key, toString(reference));
            group.key = key;
        }

        std::map<std::string, int> state;
        std::vector<std::string> order;
        std::function<bool(const std::string&)> visit = [&](const std::string& name)
        {
            const int current = state[name];
            if (current == 2)
                return true;
            if (current == 1)
            {
                result.error = "Circular script assembly dependency involving '" + name + "'.";
                return false;
            }
            state[name] = 1;
            for (HString reference : groups[name].references)
            {
                const std::string dependency = toString(reference);
                if (groups.contains(dependency) && !visit(dependency))
                    return false;
            }
            state[name] = 2;
            order.push_back(name);
            return true;
        };

        for (const auto& [name, group] : groups)
        {
            if (!visit(name))
                return result;
        }
        for (const std::string& name : order)
            result.assemblies.push_back(std::move(groups[name]));
        result.succeeded = true;
        return result;
    }
}
