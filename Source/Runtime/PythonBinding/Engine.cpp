#include "PyEngineRefs.h"

#include <Core/Common/Guid.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>
#include <Core/Reflection/Reflection.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>

namespace hyp::py
{

    namespace
    {
        std::string classNameOf(const Class* clazz)
        {
            return std::string(clazz->getName().toStringView());
        }

        Class* componentClassFilter(pybind11::handle type)
        {
            Class* clazz = resolveClassArgument(type);
            if (!clazz->isDerivedFrom(Component::staticClass()))
                throw pybind11::value_error("'" + classNameOf(clazz) + "' is not a Component class.");
            return clazz;
        }

        Class* concreteComponentClass(pybind11::handle type)
        {
            Class* clazz = componentClassFilter(type);
            if (clazz->isAbstract())
                throw pybind11::value_error("'" + classNameOf(clazz) + "' is abstract and cannot be added to an entity.");
            return clazz;
        }

        void validateReparent(const Entity& child, const Entity* parent)
        {
            if (!parent)
                return;

            if (child.getScene() != parent->getScene())
                throw pybind11::value_error("Entities must belong to the same scene.");

            for (const Entity* ancestor = parent; ancestor; ancestor = ancestor->getParent())
            {
                if (ancestor == &child)
                    throw pybind11::value_error("An entity cannot be parented to itself or to one of its descendants.");
            }
        }

        std::vector<pybind11::object> wrapComponents(const Entity& entity, Class* filter)
        {
            std::vector<pybind11::object> components;
            for (Component* component : entity.getAllComponents())
            {
                if (!filter || component->getClass()->isDerivedFrom(filter))
                    components.push_back(wrapObject(component));
            }
            return components;
        }

        void bindTransform(pybind11::class_<TransformRef, ObjectRef>& transform)
        {
            transform
                .def_property("local_position",
                    [](const TransformRef& self) { return self.get().getLocalPosition(); },
                    [](const TransformRef& self, double3 value) { self.get().setLocalPosition(value); })
                .def_property("local_rotation",
                    [](const TransformRef& self) { return self.get().getLocalRotation(); },
                    [](const TransformRef& self, Quaternion value) { self.get().setLocalRotation(value); })
                .def_property("local_scale",
                    [](const TransformRef& self) { return self.get().getLocalScale(); },
                    [](const TransformRef& self, float3 value) { self.get().setLocalScale(value); })
                .def_property("world_position",
                    [](const TransformRef& self) { return self.get().getWorldPosition(); },
                    [](const TransformRef& self, double3 value) { self.get().setWorldPosition(value); })
                .def_property("world_rotation",
                    [](const TransformRef& self) { return self.get().getWorldRotation(); },
                    [](const TransformRef& self, Quaternion value) { self.get().setWorldRotation(value); })
                .def_property("world_scale",
                    [](const TransformRef& self) { return self.get().getWorldScale(); },
                    [](const TransformRef& self, float3 value) { self.get().setWorldScale(value); })
                .def_property_readonly("local_forward_vector", [](const TransformRef& self) { return self.get().getLocalForwardVector(); })
                .def_property_readonly("local_right_vector", [](const TransformRef& self) { return self.get().getLocalRightVector(); })
                .def_property_readonly("local_up_vector", [](const TransformRef& self) { return self.get().getLocalUpVector(); })
                .def_property_readonly("world_forward_vector", [](const TransformRef& self) { return self.get().getWorldForwardVector(); })
                .def_property_readonly("world_right_vector", [](const TransformRef& self) { return self.get().getWorldRightVector(); })
                .def_property_readonly("world_up_vector", [](const TransformRef& self) { return self.get().getWorldUpVector(); })
                .def_readonly_static("forward_vector", &Transform::ForwardVector)
                .def_readonly_static("right_vector", &Transform::RightVector)
                .def_readonly_static("up_vector", &Transform::UpVector);
        }

        void bindComponent(pybind11::class_<ComponentRef, ObjectRef>& component)
        {
            component.def_property_readonly("entity",
                [](const ComponentRef& self) { return makeOptionalRef<EntityRef>(self.get().getEntity()); });
        }

        void bindEntity(pybind11::class_<EntityRef, ObjectRef>& entity)
        {
            entity
                .def_property("name",
                    [](const EntityRef& self) { return self.get().getName(); },
                    [](const EntityRef& self, HString name) { self.get().setName(name); })
                .def_property_readonly("transform",
                    [](const EntityRef& self) { return makeRef<TransformRef>(self.get().getTransform()); })
                .def_property_readonly("scene",
                    [](const EntityRef& self) { return makeOptionalRef<SceneRef>(self.get().getScene()); })
                .def_property_readonly("parent",
                    [](const EntityRef& self) { return makeOptionalRef<EntityRef>(self.get().getParent()); })
                .def_property_readonly("children", [](const EntityRef& self)
                {
                    const Entity& parent = self.get();
                    std::vector<EntityRef> children;
                    for (size_t i = 0; i < parent.getChildCount(); ++i)
                    {
                        if (const Entity* child = parent.getChild(i))
                            children.push_back(makeRef<EntityRef>(*child));
                    }
                    return children;
                })
                .def_property("sibling_index",
                    [](const EntityRef& self) { return self.get().getSiblingIndex(); },
                    [](const EntityRef& self, size_t index)
                    {
                        if (!self.get().setSiblingIndex(index))
                            throw pybind11::value_error("Invalid sibling index.");
                    })
                .def_property("visible",
                    [](const EntityRef& self) { return self.get().isVisible(); },
                    [](const EntityRef& self, bool visible) { self.get().setVisible(visible); })
                .def_property("mobility",
                    [](const EntityRef& self) { return self.get().getMobility(); },
                    [](const EntityRef& self, Mobility mobility) { self.get().setMobility(mobility); })
                .def("set_parent", [](const EntityRef& self, std::optional<EntityRef> parent, ReparentMode mode)
                {
                    Entity& child = self.get();
                    Entity* newParent = parent ? &parent->get() : nullptr;
                    validateReparent(child, newParent);
                    return child.setParent(newParent, mode);
                }, pybind11::arg("parent"), pybind11::arg("mode") = ReparentMode::Keep_World)
                .def("add_child", [](const EntityRef& self, const EntityRef& child, ReparentMode mode)
                {
                    Entity& parent = self.get();
                    Entity& target = child.get();
                    validateReparent(target, &parent);
                    parent.addChild(&target, mode);
                }, pybind11::arg("child"), pybind11::arg("mode") = ReparentMode::Keep_World)
                .def("remove_child", [](const EntityRef& self, const EntityRef& child, ReparentMode mode)
                {
                    Entity& parent = self.get();
                    Entity& target = child.get();
                    return target.getParent() == &parent && parent.removeChild(&target, mode);
                }, pybind11::arg("child"), pybind11::arg("mode") = ReparentMode::Keep_World)
                .def("add_component", [](const EntityRef& self, pybind11::object type) -> pybind11::object
                {
                    return wrapObject(self.get().addComponent(concreteComponentClass(type)));
                }, pybind11::arg("type"))
                .def("get_component", [](const EntityRef& self, pybind11::object type) -> pybind11::object
                {
                    return wrapObject(self.get().getComponent(componentClassFilter(type)));
                }, pybind11::arg("type"))
                .def("get_components", [](const EntityRef& self, pybind11::object type)
                {
                    return wrapComponents(self.get(), type.is_none() ? nullptr : componentClassFilter(type));
                }, pybind11::arg("type") = pybind11::none())
                .def_property_readonly("components", [](const EntityRef& self) { return wrapComponents(self.get(), nullptr); })
                .def("remove_component", [](const EntityRef& self, const ComponentRef& component)
                {
                    return self.get().removeComponent(&component.get());
                }, pybind11::arg("component"));
        }

        void bindScene(pybind11::class_<SceneRef, ObjectRef>& scene)
        {
            scene
                .def("create_entity", [](const SceneRef& self, HString name)
                {
                    Entity* entity = self.get().createEntity(name);
                    if (!entity)
                        throw std::runtime_error("The scene failed to create an entity.");
                    return makeRef<EntityRef>(*entity);
                }, pybind11::arg("name"))
                .def("destroy_entity", [](const SceneRef& self, const EntityRef& entity, bool destroyChildren)
                {
                    Scene& owner = self.get();
                    Entity& target = entity.get();
                    if (target.getScene() != &owner)
                        throw pybind11::value_error("The entity does not belong to this scene.");
                    return owner.destroyEntity(&target, destroyChildren);
                }, pybind11::arg("entity"), pybind11::arg("destroy_children") = false)
                .def("find_entity", [](const SceneRef& self, HString name)
                {
                    return makeOptionalRef<EntityRef>(self.get().findEntity(name));
                }, pybind11::arg("name"))
                .def("find_entity", [](const SceneRef& self, Guid guid)
                {
                    return makeOptionalRef<EntityRef>(self.get().findEntity(guid));
                }, pybind11::arg("guid"))
                .def_property_readonly("entities", [](const SceneRef& self)
                {
                    std::vector<EntityRef> entities;
                    for (Entity* entity : self.get().getEntities())
                        entities.push_back(makeRef<EntityRef>(*entity));
                    return entities;
                });
        }
    }

    void bindEngine(pybind11::module_& m)
    {
        pybind11::enum_<ReparentMode>(m, "ReparentMode")
            .value("Keep_World", ReparentMode::Keep_World)
            .value("Keep_Local", ReparentMode::Keep_Local)
            .value("Reset_Local", ReparentMode::Reset_Local);

        pybind11::enum_<Mobility>(m, "Mobility")
            .value("Static", Mobility::Static)
            .value("Dynamic", Mobility::Dynamic);

        pybind11::enum_<PlayState>(m, "PlayState")
            .value("Stopped", PlayState::Stopped)
            .value("Playing", PlayState::Playing)
            .value("Paused", PlayState::Paused);

        auto transform = bindObjectClass<Transform>(m, "Transform");
        auto component = bindObjectClass<Component>(m, "Component");
        auto entity = bindObjectClass<Entity>(m, "Entity");
        auto scene = bindObjectClass<Scene>(m, "Scene");

        bindTransform(transform);
        bindComponent(component);
        bindEntity(entity);
        bindScene(scene);
    }
}
