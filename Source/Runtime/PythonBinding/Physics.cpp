#include "PyEngineRefs.h"

#include <Engine/Physics/PhysicsMaterial.h>
#include <Engine/Physics/ConvexHull.h>
#include <Engine/Physics/CompoundCollision.h>
#include <Engine/Component/Collider/BoxCollider.h>
#include <Engine/Component/Collider/SphereCollider.h>
#include <Engine/Component/Collider/CapsuleCollider.h>
#include <Engine/Component/Collider/CylinderCollider.h>
#include <Engine/Component/Collider/PlaneCollider.h>
#include <Engine/Component/Collider/ConvexHullCollider.h>
#include <Engine/Component/Collider/CompoundCollider.h>
#include <Engine/Component/Joint/Joint.h>
#include <Engine/Component/Joint/FixedJoint.h>
#include <Engine/Component/Joint/HingeJoint.h>
#include <Engine/Component/Joint/SpringJoint.h>
#include <Engine/Component/Joint/PointJoint.h>

namespace hyp::py
{
    void bindPhysics(pybind11::module_& m)
    {
        using PhysicsMaterialRef = Ref<PhysicsMaterial>;
        using ConvexHullRef = Ref<ConvexHull>;
        using CompoundCollisionRef = Ref<CompoundCollision>;
        using JointRef = Ref<Joint, ComponentRef>;

        pybind11::enum_<PhysicsMaterial::CombineMode>(m, "CombineMode")
            .value("Average", PhysicsMaterial::CombineMode::Average)
            .value("Minimum", PhysicsMaterial::CombineMode::Minimum)
            .value("Multiply", PhysicsMaterial::CombineMode::Multiply)
            .value("Maximum", PhysicsMaterial::CombineMode::Maximum);
        auto material = bindObjectClass<PhysicsMaterial>(m, "PhysicsMaterial");
        material
            .def_property("friction",
                [](const PhysicsMaterialRef& self) { return self.get().getFriction(); },
                [](const PhysicsMaterialRef& self, float value) { self.get().setFriction(value); })
            .def_property("restitution",
                [](const PhysicsMaterialRef& self) { return self.get().getRestitution(); },
                [](const PhysicsMaterialRef& self, float value) { self.get().setRestitution(value); })
            .def_property("density",
                [](const PhysicsMaterialRef& self) { return self.get().getDensity(); },
                [](const PhysicsMaterialRef& self, float value) { self.get().setDensity(value); })
            .def_property("friction_combine",
                [](const PhysicsMaterialRef& self) { return self.get().getFrictionCombine(); },
                [](const PhysicsMaterialRef& self, PhysicsMaterial::CombineMode value) { self.get().setFrictionCombine(value); })
            .def_property("restitution_combine",
                [](const PhysicsMaterialRef& self) { return self.get().getRestitutionCombine(); },
                [](const PhysicsMaterialRef& self, PhysicsMaterial::CombineMode value) { self.get().setRestitutionCombine(value); });
        auto hull = bindObjectClass<ConvexHull>(m, "ConvexHull");
        hull.def_property("convex_radius",
            [](const ConvexHullRef& self) { return self.get().getConvexRadius(); },
            [](const ConvexHullRef& self, float value) { self.get().setConvexRadius(value); })
            .def_property_readonly("point_count", [](const ConvexHullRef& self) { return self.get().getPointCount(); })
            .def("set_points", [](const ConvexHullRef& self, std::vector<float3> points) { self.get().setPoints(std::move(points)); });
        bindObjectClass<CompoundCollision>(m, "CompoundCollision");

        using BoxColliderRef = Ref<BoxCollider, ColliderRef>;
        auto boxCollider = bindObjectClass<BoxCollider, ColliderRef>(m, "BoxCollider");
        boxCollider
            .def_property("half_extent",
                [](const BoxColliderRef& self) { return self.get().getHalfExtent(); },
                [](const BoxColliderRef& self, float3 value) { self.get().setHalfExtent(value); });
        using SphereColliderRef = Ref<SphereCollider, ColliderRef>;
        auto sphereCollider = bindObjectClass<SphereCollider, ColliderRef>(m, "SphereCollider");
        sphereCollider
            .def_property("radius",
                [](const SphereColliderRef& self) { return self.get().getRadius(); },
                [](const SphereColliderRef& self, float value) { self.get().setRadius(value); });
        using CapsuleColliderRef = Ref<CapsuleCollider, ColliderRef>;
        auto capsuleCollider = bindObjectClass<CapsuleCollider, ColliderRef>(m, "CapsuleCollider");
        capsuleCollider
            .def_property("half_height",
                [](const CapsuleColliderRef& self) { return self.get().getHalfHeight(); },
                [](const CapsuleColliderRef& self, float value) { self.get().setHalfHeight(value); })
            .def_property("radius",
                [](const CapsuleColliderRef& self) { return self.get().getRadius(); },
                [](const CapsuleColliderRef& self, float value) { self.get().setRadius(value); });
        using CylinderColliderRef = Ref<CylinderCollider, ColliderRef>;
        auto cylinderCollider = bindObjectClass<CylinderCollider, ColliderRef>(m, "CylinderCollider");
        cylinderCollider
            .def_property("half_height",
                [](const CylinderColliderRef& self) { return self.get().getHalfHeight(); },
                [](const CylinderColliderRef& self, float value) { self.get().setHalfHeight(value); })
            .def_property("radius",
                [](const CylinderColliderRef& self) { return self.get().getRadius(); },
                [](const CylinderColliderRef& self, float value) { self.get().setRadius(value); });
        using PlaneColliderRef = Ref<PlaneCollider, ColliderRef>;
        auto planeCollider = bindObjectClass<PlaneCollider, ColliderRef>(m, "PlaneCollider");
        planeCollider
            .def_property("normal",
                [](const PlaneColliderRef& self) { return self.get().getNormal(); },
                [](const PlaneColliderRef& self, float3 value) { self.get().setNormal(value); })
            .def_property("constant",
                [](const PlaneColliderRef& self) { return self.get().getConstant(); },
                [](const PlaneColliderRef& self, float value) { self.get().setConstant(value); })
            .def_property("half_extent",
                [](const PlaneColliderRef& self) { return self.get().getHalfExtent(); },
                [](const PlaneColliderRef& self, float value) { self.get().setHalfExtent(value); });
        using ConvexHullColliderRef = Ref<ConvexHullCollider, ColliderRef>;
        auto convexHullCollider = bindObjectClass<ConvexHullCollider, ColliderRef>(m, "ConvexHullCollider");
        convexHullCollider.def_property("hull",
            [](const ConvexHullColliderRef& self) { return makeOptionalRef<ConvexHullRef>(self.get().getHull()); },
            [](const ConvexHullColliderRef& self, std::optional<ConvexHullRef> value) { self.get().setHull(value ? &value->get() : nullptr); });
        using CompoundColliderRef = Ref<CompoundCollider, ColliderRef>;
        auto compoundCollider = bindObjectClass<CompoundCollider, ColliderRef>(m, "CompoundCollider");
        compoundCollider.def_property("compound_collision",
            [](const CompoundColliderRef& self) { return makeOptionalRef<CompoundCollisionRef>(self.get().getCompoundCollision()); },
            [](const CompoundColliderRef& self, std::optional<CompoundCollisionRef> value) { self.get().setCompoundCollision(value ? &value->get() : nullptr); });

        auto joint = bindObjectClass<Joint, ComponentRef>(m, "Joint");
        joint.def_property("collider",
            [](const JointRef& self) { return makeOptionalRef<ColliderRef>(self.get().getCollider()); },
            [](const JointRef& self, std::optional<ColliderRef> value) { self.get().setCollider(value ? &value->get() : nullptr); });
        joint.def_property("connected_collider",
            [](const JointRef& self) { return makeOptionalRef<ColliderRef>(self.get().getConnectedCollider()); },
            [](const JointRef& self, std::optional<ColliderRef> value) { self.get().setConnectedCollider(value ? &value->get() : nullptr); });
        bindObjectClass<FixedJoint, JointRef>(m, "FixedJoint");
        using HingeJointRef = Ref<HingeJoint, JointRef>;
        auto hingeJoint = bindObjectClass<HingeJoint, JointRef>(m, "HingeJoint");
        hingeJoint
            .def_property("anchor",
                [](const HingeJointRef& self) { return self.get().getAnchor(); },
                [](const HingeJointRef& self, float3 value) { self.get().setAnchor(value); })
            .def_property("connected_anchor",
                [](const HingeJointRef& self) { return self.get().getConnectedAnchor(); },
                [](const HingeJointRef& self, float3 value) { self.get().setConnectedAnchor(value); })
            .def_property("axis",
                [](const HingeJointRef& self) { return self.get().getAxis(); },
                [](const HingeJointRef& self, float3 value) { self.get().setAxis(value); })
            .def_property("min_angle",
                [](const HingeJointRef& self) { return self.get().getMinAngle(); },
                [](const HingeJointRef& self, float value) { self.get().setMinAngle(value); })
            .def_property("max_angle",
                [](const HingeJointRef& self) { return self.get().getMaxAngle(); },
                [](const HingeJointRef& self, float value) { self.get().setMaxAngle(value); });
        using SpringJointRef = Ref<SpringJoint, JointRef>;
        auto springJoint = bindObjectClass<SpringJoint, JointRef>(m, "SpringJoint");
        springJoint
            .def_property("anchor",
                [](const SpringJointRef& self) { return self.get().getAnchor(); },
                [](const SpringJointRef& self, float3 value) { self.get().setAnchor(value); })
            .def_property("connected_anchor",
                [](const SpringJointRef& self) { return self.get().getConnectedAnchor(); },
                [](const SpringJointRef& self, float3 value) { self.get().setConnectedAnchor(value); })
            .def_property("min_distance",
                [](const SpringJointRef& self) { return self.get().getMinDistance(); },
                [](const SpringJointRef& self, float value) { self.get().setMinDistance(value); })
            .def_property("max_distance",
                [](const SpringJointRef& self) { return self.get().getMaxDistance(); },
                [](const SpringJointRef& self, float value) { self.get().setMaxDistance(value); })
            .def_property("spring_frequency",
                [](const SpringJointRef& self) { return self.get().getSpringFrequency(); },
                [](const SpringJointRef& self, float value) { self.get().setSpringFrequency(value); })
            .def_property("spring_damping",
                [](const SpringJointRef& self) { return self.get().getSpringDamping(); },
                [](const SpringJointRef& self, float value) { self.get().setSpringDamping(value); });
        using PointJointRef = Ref<PointJoint, JointRef>;
        auto pointJoint = bindObjectClass<PointJoint, JointRef>(m, "PointJoint");
        pointJoint
            .def_property("anchor",
                [](const PointJointRef& self) { return self.get().getAnchor(); },
                [](const PointJointRef& self, float3 value) { self.get().setAnchor(value); })
            .def_property("connected_anchor",
                [](const PointJointRef& self) { return self.get().getConnectedAnchor(); },
                [](const PointJointRef& self, float3 value) { self.get().setConnectedAnchor(value); });
    }
}
