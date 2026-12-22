#include "../ScriptBinding.h"

#include <Core/Common/LogSystem.h>

namespace hyp::cs
{
    static_assert(sizeof(Guid) == 16, "Guid must match the layout of the managed Guid struct.");

    namespace
    {
        std::string_view classNameOf(const Class* clazz)
        {
            return clazz ? clazz->getName().toStringView() : std::string_view("<unknown>");
        }

        ObjectHandle loadAssetRoot(Asset& asset, Class* clazz)
        {
            Class* rootClass = asset.getRootClass();
            if (!clazz || !rootClass || !rootClass->isDerivedFrom(clazz))
            {
                LOG_WARN("Asset {} has root class {}, which is not a {}",
                    asset.getPath(), classNameOf(rootClass), classNameOf(clazz));
                return {};
            }

            Object* root = asset.getOrLoadRootObject();
            if (!root)
            {
                LOG_WARN("Asset {} failed to load", asset.getPath());
                return {};
            }
            return toScriptHandle(root);
        }

        const ScriptBindingModule sAssetBindings("Asset", [](ScriptBindingBuilder& api)
        {
            api.probe("IsValid", [](Asset&) -> uint8_t { return 1; });
            api.method("IsLoaded", [](Asset& asset) -> uint8_t { return asset.getState() == AssetState::Loaded; });
            api.method("GetPath", [](Asset& asset) { return asset.getPath().c_str(); });
            api.method("LoadRoot", [](Asset& asset, Class* clazz) { return loadAssetRoot(asset, clazz); });
        });

        const ScriptBindingModule sAssetManagerBindings("AssetManager", [](ScriptBindingBuilder& api)
        {
            api.function("FindByPath", [](const char* path) -> Guid
            {
                if (!path)
                    return {};
                Asset* asset = Context::get().getAssetManager().getAsset(std::string(path));
                return asset ? asset->getRootGuid() : Guid{};
            });
        });
    }
}
