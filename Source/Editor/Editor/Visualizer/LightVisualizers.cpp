#include "ComponentVisualizers.h"

#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Light/PointLight.h>
#include <Engine/Component/Light/SkyLight.h>
#include <Engine/Component/Light/SpotLight.h>

#include <Core/Math/Math.h>

namespace hyp::ed
{
    namespace
    {
        class PointLightVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const PointLight& light = static_cast<const PointLight&>(component);
                setRepresentative(slot, kVisualizationPriorityLight, VisualizationIconType::Light, false);

                VisualizationWireframeSphere sphere;
                sphere.radius = light.getAttenuationRadius();
                slot.detailItems.wireframeSpheres.push_back(sphere);
                slot.bounds = Sphered(double3(0.0), sphere.radius);
            }
        };

        class SpotLightVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const SpotLight& light = static_cast<const SpotLight&>(component);
                setRepresentative(slot, kVisualizationPriorityLight, VisualizationIconType::Light, false);

                VisualizationWireframeSphericalCone outerCone;
                outerCone.range = light.getAttenuationRadius();
                outerCone.halfAngle = light.getOuterConeAngle() * (Math::PI / 180.0f);
                slot.detailItems.wireframeSphericalCones.push_back(outerCone);

                if (light.getInnerConeAngle() > 0.0f)
                {
                    VisualizationWireframeSphericalCone innerCone = outerCone;
                    innerCone.halfAngle = light.getInnerConeAngle() * (Math::PI / 180.0f);
                    innerCone.color = float4(1.0f, 1.0f, 1.0f, 0.5f);
                    slot.detailItems.wireframeSphericalCones.push_back(innerCone);
                }

                slot.bounds = Sphered(double3(0.0), outerCone.range);
            }
        };

        using LightIconVisualizer = IconVisualizer<kVisualizationPriorityLight, VisualizationIconType::Light>;
        using SkyLightIconVisualizer = IconVisualizer<kVisualizationPriorityLight, VisualizationIconType::SkyLight>;

        ComponentVisualizerRegistrar<PointLight, PointLightVisualizer> gPointLightVisualizer;
        ComponentVisualizerRegistrar<SpotLight, SpotLightVisualizer> gSpotLightVisualizer;
        ComponentVisualizerRegistrar<DirectionalLight, LightIconVisualizer> gDirectionalLightVisualizer;
        ComponentVisualizerRegistrar<SkyLight, SkyLightIconVisualizer> gSkyLightVisualizer;
    }
}
