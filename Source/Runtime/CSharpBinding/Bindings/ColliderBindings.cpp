#include "../ScriptBinding.h"

#include <Engine/Component/Collider/Collider.h>
#include <Engine/Component/Collider/SphereCollider.h>

namespace hyp::cs
{
    HString* resolveHStringForInput(uintptr_t handle) noexcept;

    namespace
    {
        const ScriptBindingModule sColliderBindings("Collider", [](ScriptBindingBuilder& api)
        {
            api.method("IsTrigger", [](Collider& collider) -> uint8_t { return collider.isTrigger() ? 1 : 0; });
            api.method("GetMotionType", [](Collider& c) -> int32_t { return static_cast<int32_t>(c.getMotionType()); });
            api.method("SetMotionType", [](Collider& c, int32_t v) { c.setMotionType(static_cast<MotionType>(v)); });
            api.method("GetLinearDamping", [](Collider& c) { return c.getLinearDamping(); });
            api.method("SetLinearDamping", [](Collider& c, float v) { c.setLinearDamping(v); });
            api.method("GetAngularDamping", [](Collider& c) { return c.getAngularDamping(); });
            api.method("SetAngularDamping", [](Collider& c, float v) { c.setAngularDamping(v); });
            api.method("GetMass", [](Collider& c) -> float { return static_cast<float>(c.getMass()); });
            api.method("SetMass", [](Collider& c, float v) { c.setMass(static_cast<float>(v)); });
            api.method("SetTrigger", [](Collider& c, uint8_t v) { c.setTrigger(v != 0); });
            api.method("GetLayer", [](Collider& c) { return toScriptString(c.getLayer().toStringView()); });
            api.method("SetLayer", [](Collider& c, uintptr_t v) { if (HString* name = resolveHStringForInput(v)) c.setLayer(*name); });
            api.method("GetOverrideMass", [](Collider& c) -> uint8_t { return c.isOverrideMass() ? 1 : 0; });
            api.method("SetOverrideMass", [](Collider& c, uint8_t v) { c.setOverrideMass(v != 0); });
            api.method("GetCenter", [](Collider& c) { return c.getCenter(); });
            api.method("MoveTo", [](Collider& c, double3 p, Quaternion q, float dt) { c.moveTo(p, q, dt); });
            api.method("GetWorldCenter", [](Collider& c) { return c.getWorldCenter(); });
            api.method("AddForce", [](Collider& c, float3 v) { c.addForce(v); });
            api.method("AddForceAtPosition", [](Collider& c, float3 v, double3 p) { c.addForceAtPosition(v, p); });
            api.method("AddForceAtLocalPosition", [](Collider& c, float3 v, float3 p) { c.addForceAtLocalPosition(v, p); });
            api.method("AddTorque", [](Collider& c, float3 v) { c.addTorque(v); });
            api.method("AddImpulseAtPosition", [](Collider& c, float3 v, double3 p) { c.addImpulseAtPosition(v, p); });
            api.method("SetLinearVelocity", [](Collider& c, float3 v) { c.setLinearVelocity(v); });
            api.method("SetAngularVelocity", [](Collider& c, float3 v) { c.setAngularVelocity(v); });
            api.method("AddImpulse", [](Collider& c, float3 v, uint8_t change) { c.addImpulse(v, change != 0); });
            api.method("AddRadialImpulse", [](Collider& c, double3 p, float radius, float strength, uint8_t falloff, uint8_t change) { c.addRadialImpulse(p, radius, strength, static_cast<PhysicsRadialFalloff>(falloff), change != 0); });
            api.method("GetLinearVelocity", [](Collider& c) { return c.getLinearVelocity(); });
            api.method("GetAngularVelocity", [](Collider& c) { return c.getAngularVelocity(); });
        });

        const ScriptBindingModule sSphereColliderBindings("SphereCollider", [](ScriptBindingBuilder& api)
        {
            api.method("GetRadius", [](SphereCollider& collider) { return collider.getRadius(); });
            api.method("SetRadius", [](SphereCollider& collider, float radius) { collider.setRadius(radius); });
        });
    }
}
