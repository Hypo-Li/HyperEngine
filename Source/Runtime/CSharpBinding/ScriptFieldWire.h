#pragma once

#include <Engine/Script/ScriptFieldValue.h>

#include <cstdint>
#include <span>
#include <vector>

namespace hyp::cs
{
    std::vector<uint8_t> serializeFieldOverrides(std::span<const ScriptFieldOverride> overrides);
}
