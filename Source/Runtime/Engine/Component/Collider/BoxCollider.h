#pragma once
#include <Core/Common/Api.h>
#include "Collider.h"

namespace hyp
{
    class HYP_API BoxCollider : public Collider
    {
        REFLECT_CLASS(BoxCollider)
    public:
        BoxCollider();

        void setHalfExtent(float3 halfExtent) noexcept
        {
            mHalfExtent = halfExtent;
        }

        float3 getHalfExtent() const noexcept
        {
            return mHalfExtent;
        }

    protected:
        ShapeDesc getShapeDesc() const override
        {
            return BoxShapeDesc{ mHalfExtent };
        }

    private:
        float3 mHalfExtent = float3(0.5f);
    };

    template <> HYP_API Type* Reflection::createType<BoxCollider>();
}
