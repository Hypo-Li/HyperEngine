#include "HingeJoint.h"

namespace hyp
{
    REGISTER_CLASS(HingeJoint)

    ConstraintDesc HingeJoint::getConstraintDesc() const
    {
        return HingeConstraintDesc{ mAnchor * getAnchorScale(), mConnectedAnchor * getConnectedAnchorScale(), mAxis, glm::radians(mMinAngle), glm::radians(mMaxAngle) };
    }

    template <> Type* Reflection::createType<HingeJoint>()
    {
        auto c = new TClass<HingeJoint, Joint>("HingeJoint");
        c->setDisplayName("Hinge Joint");
        c->addProperty("Anchor", &HingeJoint::mAnchor);
        c->addProperty("Connected Anchor", &HingeJoint::mConnectedAnchor);
        c->addProperty("Axis", &HingeJoint::mAxis);
        c->addProperty("Min Angle", &HingeJoint::mMinAngle)->addAttribute(attr::Range{ -180.0f, 0.0f, 1.0f })->addAttribute(attr::Format("%.1f deg"));
        c->addProperty("Max Angle", &HingeJoint::mMaxAngle)->addAttribute(attr::Range{ 0.0f, 180.0f, 1.0f })->addAttribute(attr::Format("%.1f deg"));
        return c;
    }
}
