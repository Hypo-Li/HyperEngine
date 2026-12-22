#include "PythonBinding.h"

#include <Core/Common/Guid.h>
#include <Core/Reflection/Reflection.h>

#include <functional>
#include <unordered_map>

namespace hyp::py
{

    namespace
    {
        struct Registry
        {
            std::unordered_map<const Class*, pybind11::object (*)(ObjectHandle)> wrappers;
            std::unordered_map<const PyObject*, Class*> classes;
        };

        Registry& registry()
        {
            static Registry* instance = new Registry;
            return *instance;
        }

        std::string describeHandle(ObjectHandle handle)
        {
            const std::string className = handle.clazz ? std::string(handle.clazz->getName().toStringView()) : "null";
            return "<hyp.Object " + className + " slot=" + std::to_string(handle.slot)
                + " generation=" + std::to_string(handle.generation) + ">";
        }
    }

    Object* resolveObject(ObjectHandle handle)
    {
        Object* object = handle.clazz ? handle.clazz->resolve(handle) : nullptr;
        if (!object)
            throw StaleHandleError("The engine object no longer exists.");
        return object;
    }

    void registerObjectClass(Class* clazz, pybind11::handle pythonType, pybind11::object (*wrap)(ObjectHandle))
    {
        registry().wrappers[clazz] = wrap;
        registry().classes[pythonType.ptr()] = clazz;
    }

    pybind11::object wrapObject(const Object* object)
    {
        if (!object)
            return pybind11::none();

        for (const Class* clazz = object->getClass(); clazz; clazz = clazz->getBaseClass())
        {
            const auto it = registry().wrappers.find(clazz);
            if (it != registry().wrappers.end())
                return it->second(object->getHandle());
        }
        return pybind11::none();
    }

    Class* resolveClassArgument(pybind11::handle value)
    {
        if (pybind11::isinstance<pybind11::str>(value))
        {
            const std::string name = value.cast<std::string>();
            Class* clazz = Reflection::getClass(HString(name));
            if (!clazz)
                throw pybind11::value_error("Unknown class '" + name + "'.");
            return clazz;
        }

        const auto it = registry().classes.find(value.ptr());
        if (it == registry().classes.end())
            throw pybind11::type_error("Expected a class name or an engine class.");
        return it->second;
    }

    void bindObject(pybind11::module_& m)
    {
        pybind11::register_exception<StaleHandleError>(m, "StaleHandleError", PyExc_RuntimeError);

        pybind11::class_<ObjectRef> object(m, "Object");
        registerObjectClass(Object::staticClass(), object,
            [](ObjectHandle handle) -> pybind11::object { return pybind11::cast(ObjectRef(handle)); });

        object
            .def_property_readonly("guid", [](const ObjectRef& self) { return resolveObject(self.handle)->getGuid(); })
            .def_property_readonly("class_name", [](const ObjectRef& self)
            {
                return std::string(resolveObject(self.handle)->getClass()->getName().toStringView());
            })
            .def_property_readonly("is_valid", [](const ObjectRef& self)
            {
                return self.handle.clazz && self.handle.clazz->resolve(self.handle) != nullptr;
            })
            .def("is_a", [](const ObjectRef& self, pybind11::object type)
            {
                return resolveObject(self.handle)->getClass()->isDerivedFrom(resolveClassArgument(type));
            }, pybind11::arg("type"))
            .def("as_", [](const ObjectRef& self, pybind11::object type) -> pybind11::object
            {
                Object* target = resolveObject(self.handle);
                return target->getClass()->isDerivedFrom(resolveClassArgument(type)) ? wrapObject(target) : pybind11::none();
            }, pybind11::arg("type"))
            .def("__eq__", [](const ObjectRef& a, const ObjectRef& b) { return a.handle == b.handle; }, pybind11::is_operator())
            .def("__ne__", [](const ObjectRef& a, const ObjectRef& b) { return a.handle != b.handle; }, pybind11::is_operator())
            .def("__hash__", [](const ObjectRef& self)
            {
                const uint64_t slotAndGeneration = (static_cast<uint64_t>(self.handle.slot) << 32) | self.handle.generation;
                return std::hash<const void*>{}(self.handle.clazz) ^ std::hash<uint64_t>{}(slotAndGeneration);
            })
            .def("__repr__", [](const ObjectRef& self) { return describeHandle(self.handle); });
    }

}
