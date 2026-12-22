#pragma once

#include "ScriptCompilerTypes.h"

#include <Core/Common/Hash.h>

#include <filesystem>

namespace hyp
{
    class ScriptCompiler;

    class ScriptCompilerCache
    {
    public:
        explicit ScriptCompilerCache(std::filesystem::path cacheRoot);

        ScriptCompilerResult compile(ScriptCompiler* compiler,
            const ScriptCompilerRequest& request) const;

    private:
        uint128_t makeKey(const ScriptCompilerRequest& request) const;

        std::filesystem::path mCacheRoot;
    };
}
