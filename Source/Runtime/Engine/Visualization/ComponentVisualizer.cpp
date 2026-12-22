#include "ComponentVisualizer.h"
#include "../Framework/Component.h"

#include <cassert>

namespace hyp
{
    ComponentVisualizerRegistry& ComponentVisualizerRegistry::get()
    {
        static ComponentVisualizerRegistry registry;
        return registry;
    }

    void ComponentVisualizerRegistry::registerVisualizer(Class* componentClass, std::unique_ptr<ComponentVisualizer> visualizer)
    {
        auto it = mVisualizers.find(componentClass);
        if (it != mVisualizers.end())
        {
            it->second.visualizer = std::move(visualizer);
            return;
        }

        assert(mClassesByIndex.size() < kMaxVisualizerCount);
        mVisualizers.emplace(componentClass, Entry{ std::move(visualizer), static_cast<uint8_t>(mClassesByIndex.size()) });
        mClassesByIndex.push_back(componentClass);
    }

    const ComponentVisualizer* ComponentVisualizerRegistry::find(const Component& component) const
    {
        auto it = mVisualizers.find(component.getClass());
        return it != mVisualizers.end() ? it->second.visualizer.get() : nullptr;
    }

    std::optional<uint8_t> ComponentVisualizerRegistry::getVisualizerIndex(const Class* componentClass) const
    {
        auto it = mVisualizers.find(const_cast<Class*>(componentClass));
        if (it == mVisualizers.end())
            return std::nullopt;
        return it->second.index;
    }
}
