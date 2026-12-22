#include "ScriptSourceCollector.h"

#include <Core/Asset/AssetManager.h>
#include <Engine/Script/Script.h>

#include <cassert>

namespace hyp
{
    std::vector<ScriptCompilerSource> ScriptSourceCollector::collect(AssetManager* assetManager)
    {
        assert(assetManager);

        std::vector<ScriptCompilerSource> sources;
        assetManager->forEachAsset([&sources](Asset* asset)
        {
            const bool restoreUnloadedState = asset->getState() == AssetState::Unloaded;
            {
                Script* script = asset->getOrLoadRootObject<Script>();
                if (script)
                {
                    ScriptCompilerSource& source = sources.emplace_back();
                    source.path = asset->getPath();
                    source.source = script->getSource();
                    source.assemblyName = script->getAssemblyName();
                    source.references = script->getReferences();
                }
            }

            if (restoreUnloadedState)
                asset->tryUnload();
        }, Script::staticClass());
        return sources;
    }
}
