#pragma once
#include <Engine/Visualization/ComponentVisualizer.h>

#include <cstdint>

namespace hyp::ed
{
    inline constexpr uint8_t kVisualizationPriorityRenderer = 100;
    inline constexpr uint8_t kVisualizationPriorityDecal = 90;
    inline constexpr uint8_t kVisualizationPriorityLight = 80;
    inline constexpr uint8_t kVisualizationPriorityCamera = 70;
    inline constexpr uint8_t kVisualizationPriorityCollider = 60;
    inline constexpr uint8_t kVisualizationPriorityJoint = 50;
    inline constexpr uint8_t kVisualizationPriorityEnvironment = 40;

    inline void setRepresentative(VisualizationSlot& slot, uint8_t priority, VisualizationIconType iconType, bool hasOwnVisual)
    {
        slot.priority = priority;
        slot.hasOwnVisual = hasOwnVisual;
        slot.icon.type = iconType;
        slot.icon.size = kVisualizationDefaultIconSize;
    }

    template <uint8_t PRIORITY, VisualizationIconType ICON_TYPE>
    class IconVisualizer : public ComponentVisualizer
    {
    public:
        void build(const Component&, VisualizationSlot& slot) const override
        {
            setRepresentative(slot, PRIORITY, ICON_TYPE, false);
        }
    };
}
