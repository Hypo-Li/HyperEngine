#pragma once

#include "ScriptCompilerTypes.h"

#include <vector>

namespace hyp
{
    class AssetManager;

    // 主线程上从资产注册表收集 Script 源码。收集完成后不保留任何 Script/Object 引用，
    // 原本未加载的资产会被恢复为未加载状态。
    class ScriptSourceCollector
    {
    public:
        static std::vector<ScriptCompilerSource> collect(AssetManager* assetManager);
    };
}
