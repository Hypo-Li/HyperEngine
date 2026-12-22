#include "BoxSphereBounds.h"

namespace hyp
{
    template <> Type* Reflection::createType<BoxSphereBoundsf>()
    {
        auto s = new TStructure<BoxSphereBoundsf>("BoxSphereBoundsf");
        s->addProperty("Center", &BoxSphereBoundsf::mCenter);
        s->addProperty("Box Extent", &BoxSphereBoundsf::mBoxExtent);
        s->addProperty("Sphere Radius", &BoxSphereBoundsf::mSphereRadius);
        return s;
    }

    template <> Type* Reflection::createType<BoxSphereBoundsd>()
    {
        auto s = new TStructure<BoxSphereBoundsd>("BoxSphereBoundsd");
        s->addProperty("Center", &BoxSphereBoundsd::mCenter);
        s->addProperty("Box Extent", &BoxSphereBoundsd::mBoxExtent);
        s->addProperty("Sphere Radius", &BoxSphereBoundsd::mSphereRadius);
        return s;
    }
}
