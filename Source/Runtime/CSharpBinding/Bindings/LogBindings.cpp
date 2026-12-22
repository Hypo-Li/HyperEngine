#include "../ScriptBinding.h"

#include <Core/Common/LogSystem.h>

#include <algorithm>

namespace hyp::cs
{
    namespace
    {
        const ScriptBindingModule sLogBindings("Log", [](ScriptBindingBuilder& api)
        {
            api.function("Write", [](int32_t level, const char* message)
            {
                const int32_t clamped = std::clamp(level, 0, static_cast<int32_t>(kLogLevelCount) - 1);
                LogSystem::get().log(std::source_location::current(), static_cast<LogLevel>(clamped),
                    "{}", message ? message : "");
            });
        });
    }
}
