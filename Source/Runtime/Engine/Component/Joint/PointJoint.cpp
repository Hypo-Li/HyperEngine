#include "PointJoint.h"

namespace hyp
{
    REGISTER_CLASS(PointJoint)

    ConstraintDesc PointJoint::getConstraintDesc() const
    {
        return PointConstraintDesc{ mAnchor * getAnchorScale(), mConnectedAnchor * getConnectedAnchorScale() };
    }

    template <> Type* Reflection::createType<PointJoint>()
    {
        auto c = new TClass<PointJoint, Joint>("PointJoint");
        c->setDisplayName("Point Joint");
        c->addProperty("Anchor", &PointJoint::mAnchor);
        c->addProperty("Connected Anchor", &PointJoint::mConnectedAnchor);
        return c;
    }
}
