#pragma once

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Sphere.h>

namespace hyp
{
    class Entity;
}

namespace hyp::ed
{
    Boxd computeEntityBoundingBox(Entity& entity, bool includeChildren);
    Sphered computeEntityBoundingSphere(Entity& entity, bool includeChildren);
    BoxSphereBoundsd computeEntityBounds(Entity& entity, bool includeChildren);
}
