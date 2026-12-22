#include "EntityBounds.h"

#include <Engine/Component/Renderer/Renderer.h>
#include <Engine/Framework/Entity.h>

#include <algorithm>

namespace hyp::ed
{
    namespace
    {
        struct EntityBounds
        {
            Boxd box;
            Sphered sphere;
        };

        EntityBounds collectBounds(Entity& entity, bool includeChildren)
        {
            EntityBounds bounds;
            for (Renderer* renderer : entity.getComponents<Renderer>())
            {
                const BoxSphereBoundsd rendererBounds = renderer->computeBounds();
                bounds.box += rendererBounds.getBox();
                bounds.sphere += rendererBounds.getSphere();
            }
            if (includeChildren)
            {
                for (size_t i = 0; i < entity.getChildCount(); ++i)
                {
                    const EntityBounds child = collectBounds(*entity.getChild(i), true);
                    bounds.box += child.box;
                    bounds.sphere += child.sphere;
                }
            }
            return bounds;
        }
    }

    BoxSphereBoundsd computeEntityBounds(Entity& entity, bool includeChildren)
    {
        const EntityBounds combined = collectBounds(entity, includeChildren);
        if (combined.sphere.getRadius() < 0.0)
            return BoxSphereBoundsd(entity.getTransform().getWorldPosition(), double3(0.0), 0.0);

        const BoxSphereBoundsd bounds(combined.box);
        const double radius = std::min(bounds.getSphereRadius(),
            combined.sphere.getRadius() + glm::length(combined.sphere.getCenter() - bounds.getCenter()));
        return BoxSphereBoundsd(bounds.getCenter(), bounds.getBoxExtent(), radius);
    }

    Boxd computeEntityBoundingBox(Entity& entity, bool includeChildren)
    {
        const EntityBounds combined = collectBounds(entity, includeChildren);
        if (combined.box.getMin().x > combined.box.getMax().x)
        {
            const double3 position = entity.getTransform().getWorldPosition();
            return Boxd(position, position);
        }
        return combined.box;
    }

    Sphered computeEntityBoundingSphere(Entity& entity, bool includeChildren)
    {
        const EntityBounds combined = collectBounds(entity, includeChildren);
        if (combined.sphere.getRadius() < 0.0)
            return Sphered(entity.getTransform().getWorldPosition(), 0.0);
        return combined.sphere;
    }
}
