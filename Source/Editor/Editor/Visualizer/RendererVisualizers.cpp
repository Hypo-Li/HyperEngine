#include "ComponentVisualizers.h"

#include <Engine/Component/Renderer/DecalRenderer.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>
#include <Engine/Component/Renderer/SplineMeshRenderer.h>
#include <Engine/Component/Renderer/SpriteRenderer.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Component/Renderer/TextRenderer.h>

#include <Core/Math/Math.h>

namespace hyp::ed
{
    namespace
    {
        template <typename RendererT>
        class MeshRendererVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const RendererT& renderer = static_cast<const RendererT&>(component);
                setRepresentative(slot, kVisualizationPriorityRenderer, VisualizationIconType::Mesh, renderer.getMesh() != nullptr);
            }
        };

        class SpriteRendererVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const SpriteRenderer& renderer = static_cast<const SpriteRenderer&>(component);
                setRepresentative(slot, kVisualizationPriorityRenderer, VisualizationIconType::Quad, renderer.getMaterial() != nullptr);
            }
        };

        class TextRendererVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const TextRenderer& renderer = static_cast<const TextRenderer&>(component);
                setRepresentative(slot, kVisualizationPriorityRenderer, VisualizationIconType::Quad, renderer.getMaterial() != nullptr && !renderer.getText().empty());
            }
        };

        class DecalRendererVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const DecalRenderer& renderer = static_cast<const DecalRenderer&>(component);
                setRepresentative(slot, kVisualizationPriorityDecal, VisualizationIconType::Decal, false);

                VisualizationWireframeBox box;
                box.halfExtents = renderer.getDecalSize();
                slot.detailItems.wireframeBoxes.push_back(box);
                slot.bounds = Sphered(double3(0.0), Math::length(box.halfExtents));
            }
        };

        ComponentVisualizerRegistrar<StaticMeshRenderer, MeshRendererVisualizer<StaticMeshRenderer>> gStaticMeshRendererVisualizer;
        ComponentVisualizerRegistrar<SkeletalMeshRenderer, MeshRendererVisualizer<SkeletalMeshRenderer>> gSkeletalMeshRendererVisualizer;
        ComponentVisualizerRegistrar<SplineMeshRenderer, MeshRendererVisualizer<SplineMeshRenderer>> gSplineMeshRendererVisualizer;
        ComponentVisualizerRegistrar<SpriteRenderer, SpriteRendererVisualizer> gSpriteRendererVisualizer;
        ComponentVisualizerRegistrar<TextRenderer, TextRendererVisualizer> gTextRendererVisualizer;
        ComponentVisualizerRegistrar<DecalRenderer, DecalRendererVisualizer> gDecalRendererVisualizer;
    }
}
