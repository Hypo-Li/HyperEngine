#pragma once

#include <Core/Math/BoxSphereBounds.h>

#include <functional>
#include <vector>

namespace hyp
{
    class Entity;
    class Scene;
}

namespace hyp::py
{
    struct Context
    {
        std::function<Scene*()> scene;
        std::function<std::vector<Entity*>()> selectedEntities;
        std::function<Entity*()> lastSelectedEntity;
        std::function<BoxSphereBoundsd(Entity&, bool)> computeEntityBounds;
    };
}
