#include "PlaneCollider.h"

#include <limits>

namespace hyp
{
    REGISTER_CLASS(PlaneCollider)

    PlaneCollider::PlaneCollider()
    {
    }

    template <> Type* Reflection::createType<PlaneCollider>()
    {
        auto c = new TClass<PlaneCollider, Collider>("PlaneCollider");
        c->setDisplayName("Plane Collider");
        c->addProperty("Normal", &PlaneCollider::mNormal);
        c->addProperty("Constant", &PlaneCollider::mConstant);
        c->addProperty("Half Extent", &PlaneCollider::mHalfExtent)->addAttribute(attr::Range{ 0.0f, std::numeric_limits<float>::max(), 1.0f });
        return c;
    }
}
