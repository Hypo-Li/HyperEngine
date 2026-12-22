#include "FixedJoint.h"

namespace hyp
{
    REGISTER_CLASS(FixedJoint)

    template <> Type* Reflection::createType<FixedJoint>()
    {
        auto c = new TClass<FixedJoint, Joint>("FixedJoint");
        c->setDisplayName("Fixed Joint");
        return c;
    }
}
