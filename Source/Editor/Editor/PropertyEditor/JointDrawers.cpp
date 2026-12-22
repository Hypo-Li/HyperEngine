#include "PropertyDrawer.h"

#include <Core/Common/ObjSoftRef.h>
#include <Core/Reflection/Special/HypObjSoftRef.h>
#include <Engine/Component/Joint/Joint.h>

namespace hyp::ed
{
    namespace
    {
        PropertyDrawerRegistrar<Joint, TObjSoftRef<Collider>> gColliderDrawer("Collider",
            [](DrawContext& context, TObjSoftRef<Collider>& collider)
            {
                const auto* softRef = static_cast<const HypObjSoftRef*>(Reflection::getType<TObjSoftRef<Collider>>());
                return drawComponentSoftRef(context, *softRef, &collider, false);
            });
    }
}
