#include "SpringJoint.h"

namespace hyp
{
    REGISTER_CLASS(SpringJoint)

    ConstraintDesc SpringJoint::getConstraintDesc() const
    {
        return SpringConstraintDesc{ mAnchor * getAnchorScale(), mConnectedAnchor * getConnectedAnchorScale(), mMinDistance, mMaxDistance, mSpringFrequency, mSpringDamping };
    }

    template <> Type* Reflection::createType<SpringJoint>()
    {
        auto c = new TClass<SpringJoint, Joint>("SpringJoint");
        c->setDisplayName("Spring Joint");
        c->addProperty("Anchor", &SpringJoint::mAnchor);
        c->addProperty("Connected Anchor", &SpringJoint::mConnectedAnchor);
        c->addProperty("Min Distance", &SpringJoint::mMinDistance)->addAttribute(attr::Tooltip("Negative = distance between the anchors at creation"));
        c->addProperty("Max Distance", &SpringJoint::mMaxDistance)->addAttribute(attr::Tooltip("Negative = distance between the anchors at creation"));
        c->addProperty("Spring Frequency", &SpringJoint::mSpringFrequency)
            ->addAttribute(attr::Range{ 0.0f, 1000.0f, 0.1f })
            ->addAttribute(attr::Format("%.2f Hz"))
            ->addAttribute(attr::Tooltip("0 = rigid limit instead of a spring"));
        c->addProperty("Spring Damping", &SpringJoint::mSpringDamping)->addAttribute(attr::Range{ 0.0f, 10.0f, 0.01f });
        return c;
    }
}
