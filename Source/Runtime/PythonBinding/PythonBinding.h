#pragma once
#include "Context.h"
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <Core/Common/HString.h>
#include <Core/Object/Object.h>
#include <Core/Reflection/Class.h>

#include <cassert>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace hyp::py
{
    struct PythonHString
    {
        HString value;
    };
}

namespace pybind11::detail
{
    template <>
    struct type_caster<hyp::HString>
    {
        PYBIND11_TYPE_CASTER(hyp::HString, const_name("str"));

        bool load(handle src, bool)
        {
            if (pybind11::isinstance<hyp::py::PythonHString>(src))
            {
                value = pybind11::cast<const hyp::py::PythonHString&>(src).value;
                return true;
            }
            if (!PyUnicode_Check(src.ptr()))
                return false;

            Py_ssize_t size = 0;
            const char* data = PyUnicode_AsUTF8AndSize(src.ptr(), &size);
            if (!data)
            {
                PyErr_Clear();
                return false;
            }
            value = hyp::HString(std::string_view(data, static_cast<size_t>(size)));
            return true;
        }

        static handle cast(const hyp::HString& source, return_value_policy, handle)
        {
            const std::string_view text = source.toStringView();
            return PyUnicode_FromStringAndSize(text.empty() ? "" : text.data(), static_cast<Py_ssize_t>(text.size()));
        }
    };
}

namespace hyp
{
    class Scene;
    class Entity;
    class Component;
    class Transform;
    class Material;
    class Mesh;
    class StaticMesh;
    class MeshRenderer;
    class StaticMeshRenderer;
    class Light;
    class DirectionalLight;
    class Collider;
    class MeshCollider;
}

namespace hyp::py
{
    class StaleHandleError : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    struct ObjectRef
    {
        ObjectHandle handle{};

        ObjectRef() = default;

        explicit ObjectRef(ObjectHandle objectHandle) : handle(objectHandle)
        {
        }
    };

    Object* resolveObject(ObjectHandle handle);

    template <typename T, typename Base = ObjectRef>
    struct Ref : Base
    {
        using Base::Base;

        T& get() const
        {
            static_assert(std::is_base_of_v<Object, T>);
            Object* object = resolveObject(this->handle);
            assert(object->getClass()->isDerivedFrom(T::staticClass()));
            return *static_cast<T*>(object);
        }
    };

    template <typename R, typename T>
    R makeRef(const T& object)
    {
        return R(object.getHandle());
    }

    template <typename R, typename T>
    std::optional<R> makeOptionalRef(const T* object)
    {
        if (!object)
            return std::nullopt;
        return R(object->getHandle());
    }

    void registerObjectClass(Class* clazz, pybind11::handle pythonType, pybind11::object (*wrap)(ObjectHandle));

    pybind11::object wrapObject(const Object* object);

    Class* resolveClassArgument(pybind11::handle value);

    template <typename T, typename Base = ObjectRef>
    pybind11::class_<Ref<T, Base>, Base> bindObjectClass(pybind11::module_& m, const char* name)
    {
        using R = Ref<T, Base>;
        pybind11::class_<R, Base> pythonClass(m, name);
        registerObjectClass(T::staticClass(), pythonClass,
            [](ObjectHandle handle) -> pybind11::object { return pybind11::cast(R(handle)); });
        return pythonClass;
    }
    void bindCore(pybind11::module_& m);

    void bindObject(pybind11::module_& m);

    void bindEngine(pybind11::module_& m);

    void bindContext(pybind11::module_& m);

    void bindAssets(pybind11::module_& m);

    void bindMaterials(pybind11::module_& m);

    void bindInputMapping(pybind11::module_& m);

    void bindComponents(pybind11::module_& m);

    void bindPhysics(pybind11::module_& m);
}
