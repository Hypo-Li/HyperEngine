#pragma once

#include "ScriptCompilerTypes.h"

#include <Core/Common/Hash.h>

#include <string>
#include <vector>

namespace hyp
{
    struct ScriptAssemblyPlan
    {
        HString name;
        std::vector<ScriptCompilerSource> scripts;
        std::vector<HString> references;
        uint128_t key;
    };

    struct ScriptAssemblyPlanResult
    {
        bool succeeded = false;
        std::vector<ScriptAssemblyPlan> assemblies;
        std::string error;
    };

    class ScriptAssemblyPlanner
    {
    public:
        static ScriptAssemblyPlanResult plan(const std::vector<ScriptCompilerSource>& sources);
    };
}
