#include "PyEngineRefs.h"

#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>

#include <memory>

namespace hyp::py
{
    void bindContext(pybind11::module_& m)
    {
        pybind11::class_<Context, std::shared_ptr<Context>>(m, "Context")
            .def_property_readonly("scene", [](const Context& context)
            {
                Scene* current = context.scene ? context.scene() : nullptr;
                return makeOptionalRef<SceneRef>(current);
            })
            .def_property_readonly("selected_entities", [](const Context& context)
            {
                if (!context.selectedEntities)
                    throw std::runtime_error("Editor selection is not available in this Python host.");
                std::vector<EntityRef> entities;
                for (Entity* entity : context.selectedEntities())
                    if (entity)
                        entities.push_back(makeRef<EntityRef>(*entity));
                return entities;
            })
            .def_property_readonly("last_selected_entity", [](const Context& context)
            {
                if (!context.lastSelectedEntity)
                    throw std::runtime_error("Editor selection is not available in this Python host.");
                return makeOptionalRef<EntityRef>(context.lastSelectedEntity());
            })
            .def_property_readonly("play_state", [](const Context& context) -> std::optional<PlayState>
            {
                Scene* current = context.scene ? context.scene() : nullptr;
                return current ? std::optional<PlayState>(current->getPlayState()) : std::nullopt;
            });
        auto context = std::make_shared<Context>();
        m.attr("context") = pybind11::cast(context);

        pybind11::module_ editor = m.def_submodule("editor");
        pybind11::class_<Boxd>(editor, "Boxd")
            .def_property("min", [](const Boxd& box) { return box.getMin(); }, &Boxd::setMin)
            .def_property("max", [](const Boxd& box) { return box.getMax(); }, &Boxd::setMax)
            .def_property_readonly("center", [](const Boxd& box) { return box.getCenter(); })
            .def_property_readonly("extent", [](const Boxd& box) { return box.getExtent(); });
        pybind11::class_<BoxSphereBoundsf>(m, "BoxSphereBoundsf")
            .def_property_readonly("center", [](const BoxSphereBoundsf& bounds) { return bounds.getCenter(); })
            .def_property_readonly("box_extent", [](const BoxSphereBoundsf& bounds) { return bounds.getBoxExtent(); })
            .def_property_readonly("sphere_radius", &BoxSphereBoundsf::getSphereRadius)
            .def_property_readonly("box", &BoxSphereBoundsf::getBox)
            .def_property_readonly("sphere", &BoxSphereBoundsf::getSphere);
        pybind11::class_<BoxSphereBoundsd>(m, "BoxSphereBoundsd")
            .def_property_readonly("center", [](const BoxSphereBoundsd& bounds) { return bounds.getCenter(); })
            .def_property_readonly("box_extent", [](const BoxSphereBoundsd& bounds) { return bounds.getBoxExtent(); })
            .def_property_readonly("sphere_radius", &BoxSphereBoundsd::getSphereRadius)
            .def_property_readonly("box", &BoxSphereBoundsd::getBox)
            .def_property_readonly("sphere", &BoxSphereBoundsd::getSphere);
        editor.def("compute_entity_bounds", [context](const EntityRef& entity, bool includeChildren)
        {
            if (!context->computeEntityBounds)
                throw std::runtime_error("Editor bounds computation is not available in this Python host.");
            return context->computeEntityBounds(entity.get(), includeChildren);
        }, pybind11::arg("entity"), pybind11::arg("include_children") = false);
    }
}
