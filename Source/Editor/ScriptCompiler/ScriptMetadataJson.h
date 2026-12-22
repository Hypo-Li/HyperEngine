#pragma once

#include "ScriptCompilerTypes.h"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace hyp::ScriptMetadataJson
{
    std::string toText(const std::vector<ScriptFileMetadata>& metadata);

    bool fromText(std::string_view text, std::vector<ScriptFileMetadata>& metadata);

    std::vector<ScriptFileMetadata> fromJson(const nlohmann::json& document);
}
