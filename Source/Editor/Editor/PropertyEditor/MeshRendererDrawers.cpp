#include "PropertyDrawer.h"
#include "../AssetComboEd.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Component/Renderer/MeshRenderer.h>
#include <Engine/Context.h>
#include <Engine/Material/Material.h>

#include <string>
#include <vector>

namespace hyp::ed
{
    namespace
    {
        Material* resolveMaterialAsset(AssetManager& assetManager, Guid guid)
        {
            Asset* asset = guid.isValid() ? assetManager.getAsset(guid) : nullptr;
            return asset ? asset->getOrLoadRootObject<Material>() : nullptr;
        }

        PropertyGroupDrawerRegistrar<MeshRenderer> gOverrideMaterialsDrawer("Override Materials",
            [](GroupDrawContext& context)
            {
                using Slots = std::vector<Material*>;
                auto& renderer = static_cast<MeshRenderer&>(context.object);
                AssetManager& assetManager = Context::get().getAssetManager();

                const uint32_t count = static_cast<uint32_t>(context.current<Slots>().size());
                for (uint32_t i = 0; i < count; ++i)
                {
                    const std::string label = "Material " + std::to_string(i);
                    Material* effective = renderer.getEffectiveMaterial(i);
                    Guid guid = effective ? effective->getGuid() : Guid();
                    const bool overridden = context.current<Slots>()[i] != nullptr;

                    context.row({ label.c_str(), 2.0f, true, overridden },
                        [&]
                        {
                            if (!AssetComboEd("##Material", assetManager, Material::staticClass(), true, guid, context.assetBrowser, context.thumbnailProvider))
                                return false;

                            context.edit<Slots>()[i] = resolveMaterialAsset(assetManager, guid);
                            return true;
                        },
                        [&] { context.edit<Slots>()[i] = nullptr; });
                }
            });
    }
}
