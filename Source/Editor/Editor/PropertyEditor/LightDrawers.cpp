#include "PropertyDrawer.h"

#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Light/SkyLight.h>

#include <imgui.h>

#include <iterator>

namespace hyp::ed
{
    namespace
    {
        constexpr uint32_t kPrefilterResolutionOptions[] = { 128, 256, 512 };
        constexpr uint32_t kCascadeResolutionOptions[] = { 1024, 2048, 4096 };

        PropertyDrawerRegistrar<SkyLight, uint32_t> gPrefilterResolutionDrawer("Prefilter Resolution",
            [](DrawContext& context, uint32_t& resolution)
            {
                context.discrete = true;

                int index = 0;
                for (int i = 0; i < static_cast<int>(std::size(kPrefilterResolutionOptions)); ++i)
                {
                    if (kPrefilterResolutionOptions[i] == resolution)
                        index = i;
                }

                if (!ImGui::Combo("##v", &index, "128\0""256\0""512\0"))
                    return false;

                resolution = kPrefilterResolutionOptions[index];
                return true;
            });

        PropertyDrawerRegistrar<DirectionalLight, uint32_t> gCascadeResolutionDrawer("Cascade Resolution",
            [](DrawContext& context, uint32_t& resolution)
            {
                context.discrete = true;

                int index = 0;
                for (int i = 0; i < static_cast<int>(std::size(kCascadeResolutionOptions)); ++i)
                {
                    if (kCascadeResolutionOptions[i] == resolution)
                        index = i;
                }

                if (!ImGui::Combo("##v", &index, "1024\0""2048\0""4096\0"))
                    return false;

                resolution = kCascadeResolutionOptions[index];
                return true;
            });
    }
}
