#include "PyEngineRefs.h"

#include <Engine/Component/Collider/MeshCollider.h>
#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>

#include <limits>

namespace hyp::py
{

    namespace
    {
        void requireSlot(const MeshRenderer& renderer, int64_t index)
        {
            if (index < 0 || static_cast<uint64_t>(index) >= renderer.getOverrideMaterialCount())
                throw pybind11::index_error("Material slot " + std::to_string(index) + " is out of range.");
        }

        void bindMeshRenderer(pybind11::class_<MeshRendererRef, ComponentRef>& meshRenderer)
        {
            meshRenderer
                .def_property_readonly("override_material_count",
                    [](const MeshRendererRef& self) { return self.get().getOverrideMaterialCount(); })
                .def_property("sort_order",
                    [](const MeshRendererRef& self) { return static_cast<int>(self.get().getSortOrder()); },
                    [](const MeshRendererRef& self, int sortOrder)
                    {
                        if (sortOrder < std::numeric_limits<int8_t>::min() || sortOrder > std::numeric_limits<int8_t>::max())
                            throw pybind11::value_error("sort_order must fit in a signed 8-bit integer.");
                        self.get().setSortOrder(static_cast<int8_t>(sortOrder));
                    })
                .def_property("cast_shadow",
                    [](const MeshRendererRef& self) { return self.get().isCastShadow(); },
                    [](const MeshRendererRef& self, bool castShadow) { self.get().setCastShadow(castShadow); })
                .def_property("receive_decals",
                    [](const MeshRendererRef& self) { return self.get().isReceiveDecals(); },
                    [](const MeshRendererRef& self, bool receiveDecals) { self.get().setReceiveDecals(receiveDecals); })
                .def("get_override_material", [](const MeshRendererRef& self, int64_t index) -> pybind11::object
                {
                    MeshRenderer& renderer = self.get();
                    requireSlot(renderer, index);
                    return wrapObject(renderer.getOverrideMaterial(static_cast<uint32_t>(index)));
                }, pybind11::arg("index"))
                .def("set_override_material", [](const MeshRendererRef& self, int64_t index, std::optional<MaterialRef> material)
                {
                    MeshRenderer& renderer = self.get();
                    requireSlot(renderer, index);
                    renderer.setOverrideMaterial(static_cast<uint32_t>(index), material ? &material->get() : nullptr);
                }, pybind11::arg("index"), pybind11::arg("material"))
                .def("get_effective_material", [](const MeshRendererRef& self, int64_t index) -> pybind11::object
                {
                    MeshRenderer& renderer = self.get();
                    requireSlot(renderer, index);
                    return wrapObject(renderer.getEffectiveMaterial(static_cast<uint32_t>(index)));
                }, pybind11::arg("index"));
        }

        void bindStaticMeshRenderer(pybind11::class_<StaticMeshRendererRef, MeshRendererRef>& staticMeshRenderer)
        {
            staticMeshRenderer.def_property("mesh",
                [](const StaticMeshRendererRef& self) { return makeOptionalRef<StaticMeshRef>(self.get().getMesh()); },
                [](const StaticMeshRendererRef& self, std::optional<StaticMeshRef> mesh)
                {
                    self.get().setMesh(mesh ? &mesh->get() : nullptr);
                });
        }

        void bindLight(pybind11::class_<LightRef, ComponentRef>& light)
        {
            light
                .def_property("intensity",
                    [](const LightRef& self) { return self.get().getIntensity(); },
                    [](const LightRef& self, float intensity) { self.get().setIntensity(intensity); })
                .def_property("color",
                    [](const LightRef& self) { return self.get().getColor(); },
                    [](const LightRef& self, float3 color) { self.get().setColor(color); })
                .def_property("use_temperature",
                    [](const LightRef& self) { return self.get().isUseTemperature(); },
                    [](const LightRef& self, bool useTemperature) { self.get().setUseTemperature(useTemperature); })
                .def_property("temperature",
                    [](const LightRef& self) { return self.get().getTemperature(); },
                    [](const LightRef& self, float temperature) { self.get().setTemperature(temperature); })
                .def_property("cast_shadows",
                    [](const LightRef& self) { return self.get().isCastShadows(); },
                    [](const LightRef& self, bool castShadows) { self.get().setCastShadows(castShadows); });
        }

        void bindDirectionalLight(pybind11::class_<DirectionalLightRef, LightRef>& directionalLight)
        {
            directionalLight
                .def_property("affect_atmosphere",
                    [](const DirectionalLightRef& self) { return self.get().isAffectAtmosphere(); },
                    [](const DirectionalLightRef& self, bool affectAtmosphere) { self.get().setAffectAtmosphere(affectAtmosphere); })
                .def_property("atmosphere_sun_light_index",
                    [](const DirectionalLightRef& self) { return self.get().getAtmosphereSunLightIndex(); },
                    [](const DirectionalLightRef& self, uint32_t index) { self.get().setAtmosphereSunLightIndex(index); })
                .def_property("transition_fraction",
                    [](const DirectionalLightRef& self) { return self.get().getTransitionFraction(); },
                    [](const DirectionalLightRef& self, float fraction) { self.get().setTransitionFraction(fraction); })
                .def_property("distance_fadeout_fraction",
                    [](const DirectionalLightRef& self) { return self.get().getDistanceFadeoutFraction(); },
                    [](const DirectionalLightRef& self, float fraction) { self.get().setDistanceFadeoutFraction(fraction); })
                .def_property("shadow_caster_min_screen_radius",
                    [](const DirectionalLightRef& self) { return self.get().getShadowCasterMinScreenRadius(); },
                    [](const DirectionalLightRef& self, float radius) { self.get().setShadowCasterMinScreenRadius(radius); });
        }

        void bindCollider(pybind11::class_<ColliderRef, ComponentRef>& collider)
        {
            collider
                .def_property("is_trigger",
                    [](const ColliderRef& self) { return self.get().isTrigger(); },
                    [](const ColliderRef& self, bool trigger) { self.get().setTrigger(trigger); })
                .def_property("motion_type",
                    [](const ColliderRef& self) { return self.get().getMotionType(); },
                    [](const ColliderRef& self, MotionType motionType)
                    {
                        Collider& target = self.get();
                        if (motionType == MotionType::Dynamic && !target.supportsDynamicMotion())
                            throw pybind11::value_error("This collider type cannot be Dynamic.");
                        target.setMotionType(motionType);
                    })
                .def_property("mass",
                    [](const ColliderRef& self) { return self.get().getMass(); },
                    [](const ColliderRef& self, float mass)
                    {
                        if (mass <= 0.0f)
                            throw pybind11::value_error("mass must be positive.");
                        self.get().setMass(mass);
                    })
                .def_property("override_mass",
                    [](const ColliderRef& self) { return self.get().isOverrideMass(); },
                    [](const ColliderRef& self, bool overrideMass) { self.get().setOverrideMass(overrideMass); })
                .def_property("linear_damping",
                    [](const ColliderRef& self) { return self.get().getLinearDamping(); },
                    [](const ColliderRef& self, float value) { self.get().setLinearDamping(value); })
                .def_property("angular_damping",
                    [](const ColliderRef& self) { return self.get().getAngularDamping(); },
                    [](const ColliderRef& self, float value) { self.get().setAngularDamping(value); })
                .def_property("layer",
                    [](const ColliderRef& self) { return self.get().getLayer(); },
                    [](const ColliderRef& self, HString value) { self.get().setLayer(value); })
                .def_property("physics_material",
                    [](const ColliderRef& self) { return makeOptionalRef<Ref<PhysicsMaterial>>(self.get().getPhysicsMaterial()); },
                    [](const ColliderRef& self, std::optional<Ref<PhysicsMaterial>> value) { self.get().setPhysicsMaterial(value ? &value->get() : nullptr); })
                .def_property("center_of_mass_offset",
                    [](const ColliderRef& self) { return self.get().getCenterOfMassOffset(); },
                    [](const ColliderRef& self, float3 value) { self.get().setCenterOfMassOffset(value); })
                .def_property("override_center_of_mass",
                    [](const ColliderRef& self) { return self.get().isOverrideCenterOfMass(); },
                    [](const ColliderRef& self, bool value) { self.get().setOverrideCenterOfMass(value); })
                .def_property("center",
                    [](const ColliderRef& self) { return self.get().getCenter(); },
                    [](const ColliderRef& self, float3 center) { self.get().setCenter(center); });
        }

        void bindMeshCollider(pybind11::class_<MeshColliderRef, ColliderRef>& meshCollider)
        {
            meshCollider
                .def_property("mesh",
                    [](const MeshColliderRef& self) { return makeOptionalRef<StaticMeshRef>(self.get().getMesh()); },
                    [](const MeshColliderRef& self, std::optional<StaticMeshRef> mesh)
                    {
                        self.get().setMesh(mesh ? &mesh->get() : nullptr);
                    })
                .def_property("lod_level",
                    [](const MeshColliderRef& self) { return self.get().getLODLevel(); },
                    [](const MeshColliderRef& self, uint32_t lodLevel) { self.get().setLODLevel(lodLevel); });
        }
    }

    void bindComponents(pybind11::module_& m)
    {
        pybind11::enum_<MotionType>(m, "MotionType")
            .value("Static", MotionType::Static)
            .value("Dynamic", MotionType::Dynamic)
            .value("Kinematic", MotionType::Kinematic);

        auto meshRenderer = bindObjectClass<MeshRenderer, ComponentRef>(m, "MeshRenderer");
        auto staticMeshRenderer = bindObjectClass<StaticMeshRenderer, MeshRendererRef>(m, "StaticMeshRenderer");
        auto light = bindObjectClass<Light, ComponentRef>(m, "Light");
        auto directionalLight = bindObjectClass<DirectionalLight, LightRef>(m, "DirectionalLight");
        auto collider = bindObjectClass<Collider, ComponentRef>(m, "Collider");
        auto meshCollider = bindObjectClass<MeshCollider, ColliderRef>(m, "MeshCollider");

        bindMeshRenderer(meshRenderer);
        bindStaticMeshRenderer(staticMeshRenderer);
        bindLight(light);
        bindDirectionalLight(directionalLight);
        bindCollider(collider);
        bindMeshCollider(meshCollider);
    }

}
