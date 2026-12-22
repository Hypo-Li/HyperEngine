#pragma once
#include <Core/Common/Api.h>
#include <Renderer/Visualization/VisualizationItems.h>

#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace hyp
{
    class Class;
    class Component;

    class ComponentVisualizer
    {
    public:
        virtual ~ComponentVisualizer() = default;

        // slot.component 已经由调用方填好
        virtual void build(const Component& component, VisualizationSlot& slot) const = 0;
    };

    // 按 component.getClass() 精确匹配, 不沿基类链往上找
    class HYP_API ComponentVisualizerRegistry
    {
    public:
        ComponentVisualizerRegistry(const ComponentVisualizerRegistry&) = delete;
        ComponentVisualizerRegistry& operator=(const ComponentVisualizerRegistry&) = delete;

        static ComponentVisualizerRegistry& get();

        void registerVisualizer(Class* componentClass, std::unique_ptr<ComponentVisualizer> visualizer);

        const ComponentVisualizer* find(const Component& component) const;

        // 下标按注册顺序分配, 同一个类重复注册沿用原下标; 每次运行的取值可能不同, 不能持久化
        std::optional<uint8_t> getVisualizerIndex(const Class* componentClass) const;

        std::span<Class* const> getRegisteredClasses() const noexcept
        {
            return mClassesByIndex;
        }

    private:
        ComponentVisualizerRegistry() = default;

        struct Entry
        {
            std::unique_ptr<ComponentVisualizer> visualizer;
            uint8_t index;
        };

        std::unordered_map<Class*, Entry> mVisualizers;
        std::vector<Class*> mClassesByIndex;
    };

    template <typename ComponentT, typename VisualizerT>
    struct ComponentVisualizerRegistrar
    {
        ComponentVisualizerRegistrar()
        {
            ComponentVisualizerRegistry::get().registerVisualizer(ComponentT::staticClass(), std::make_unique<VisualizerT>());
        }
    };
}
