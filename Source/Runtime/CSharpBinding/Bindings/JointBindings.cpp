#include "../ScriptBinding.h"
#include <Engine/Component/Joint/SpringJoint.h>
#include <Engine/Component/Joint/PointJoint.h>

namespace hyp::cs
{
    namespace
    {
        const ScriptBindingModule sJointBindings("Joint", [](ScriptBindingBuilder& api)
        {
            api.method("GetCollider", [](Joint& j) { return toScriptHandle(j.getCollider()); });
            api.method("SetCollider", [](Joint& j, ObjectHandle h) { j.setCollider(ScriptTargetTraits<Collider>::resolve(h)); });
            api.method("GetConnectedCollider", [](Joint& j) { return toScriptHandle(j.getConnectedCollider()); });
            api.method("SetConnectedCollider", [](Joint& j, ObjectHandle h) { j.setConnectedCollider(ScriptTargetTraits<Collider>::resolve(h)); });
        });
        const ScriptBindingModule sPointJointBindings("PointJoint", [](ScriptBindingBuilder& api)
        {
            api.method("GetAnchor", [](PointJoint& j) { return j.getAnchor(); });
            api.method("SetAnchor", [](PointJoint& j, float3 v) { j.setAnchor(v); });
            api.method("GetConnectedAnchor", [](PointJoint& j) { return j.getConnectedAnchor(); });
            api.method("SetConnectedAnchor", [](PointJoint& j, float3 v) { j.setConnectedAnchor(v); });
        });
        const ScriptBindingModule sSpringJointBindings("SpringJoint", [](ScriptBindingBuilder& api)
        {
            api.method("GetAnchor", [](SpringJoint& j) { return j.getAnchor(); });
            api.method("SetAnchor", [](SpringJoint& j, float3 v) { j.setAnchor(v); });
            api.method("GetConnectedAnchor", [](SpringJoint& j) { return j.getConnectedAnchor(); });
            api.method("SetConnectedAnchor", [](SpringJoint& j, float3 v) { j.setConnectedAnchor(v); });
            api.method("GetMinDistance", [](SpringJoint& j) { return j.getMinDistance(); });
            api.method("SetMinDistance", [](SpringJoint& j, float v) { j.setMinDistance(v); });
            api.method("GetMaxDistance", [](SpringJoint& j) { return j.getMaxDistance(); });
            api.method("SetMaxDistance", [](SpringJoint& j, float v) { j.setMaxDistance(v); });
            api.method("GetSpringFrequency", [](SpringJoint& j) { return j.getSpringFrequency(); });
            api.method("SetSpringFrequency", [](SpringJoint& j, float v) { j.setSpringFrequency(v); });
            api.method("GetSpringDamping", [](SpringJoint& j) { return j.getSpringDamping(); });
            api.method("SetSpringDamping", [](SpringJoint& j, float v) { j.setSpringDamping(v); });
        });
    }
}
