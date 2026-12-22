#pragma once
#include <Core/Common/Api.h>
#include "Collider.h"

namespace hyp
{
    class HYP_API SphereCollider : public Collider
    {
        REFLECT_CLASS(SphereCollider)
    public:
        SphereCollider();

        void setRadius(float radius) noexcept
        {
            mRadius = radius;
        }

        float getRadius() const noexcept
        {
            return mRadius;
        }

    protected:
        ShapeDesc getShapeDesc() const override
        {
            return SphereShapeDesc{ mRadius };
        }

    private:
        float mRadius = 0.5f;
    };

    template <> HYP_API Type* Reflection::createType<SphereCollider>();
}
