#pragma once
#include <Core/Common/Api.h>
#include "../../Framework/Component.h"
#include <Core/Math/BoxSphereBounds.h>

namespace hyp
{
    class HYP_API Renderer : public Component
    {
        REFLECT_CLASS(Renderer)
    public:
        // Returns world-space bounds, or empty bounds if unavailable.
        virtual BoxSphereBoundsd computeBounds() = 0;
    };

    template <> HYP_API Type* Reflection::createType<Renderer>();
}
