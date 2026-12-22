#include "PythonBinding.h"

#include <Core/Common/Guid.h>

#include <Core/Math/Box.h>
#include <Core/Math/Sphere.h>
#include <Core/Math/Vector.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Matrix.h>

#include <pybind11/operators.h>

namespace hyp::py
{

    void bindHString(pybind11::module_& m)
    {
        pybind11::class_<PythonHString>(m, "HString")
            .def(pybind11::init([](pybind11::handle text) {
                if (!PyUnicode_Check(text.ptr()))
                    throw pybind11::type_error("HString requires a str");
                Py_ssize_t size = 0;
                const char* data = PyUnicode_AsUTF8AndSize(text.ptr(), &size);
                if (!data)
                    throw pybind11::error_already_set();
                return PythonHString{ HString(std::string_view(data, static_cast<size_t>(size))) };
            }), pybind11::arg("value"))
            .def("__str__", [](const PythonHString& self) {
                return std::string(self.value.toStringView());
            })
            .def("__repr__", [](const PythonHString& self) {
                const auto text = pybind11::cast(std::string(self.value.toStringView()));
                return "HString(" + pybind11::cast<std::string>(pybind11::repr(text)) + ")";
            })
            .def("__eq__", [](const PythonHString& self, const PythonHString& other) {
                return self.value == other.value;
            }, pybind11::is_operator())
            .def("__ne__", [](const PythonHString& self, const PythonHString& other) {
                return self.value != other.value;
            }, pybind11::is_operator())
            .def("__hash__", [](const PythonHString& self) { return self.value.getTypeHash(); });
    }

    void bindGuid(pybind11::module_& m)
    {
        pybind11::class_<Guid>(m, "Guid")
            .def(pybind11::init<>())
            .def(pybind11::init<uint32_t, uint32_t, uint32_t, uint32_t>(),
                 pybind11::arg("A"), pybind11::arg("B"), pybind11::arg("C"), pybind11::arg("D"))
            .def_readonly("A", &Guid::A)
            .def_readonly("B", &Guid::B)
            .def_readonly("C", &Guid::C)
            .def_readonly("D", &Guid::D)
            .def("is_valid", &Guid::isValid)
            .def("to_string", &Guid::toString)
            .def_static("new_guid", &Guid::newGuid)
            .def(pybind11::self == pybind11::self)
            .def(pybind11::self != pybind11::self)
            .def("__str__", &Guid::toString)
            .def("__repr__", [](const Guid& g) {
                return "Guid(\"" + std::string(g.toString()) + "\")";
            })
            .def("__hash__", [](const Guid& g) {
                return std::hash<Guid>()(g);
            });
    }

    template <typename T>
    void bindVector(pybind11::module_& m, const std::string& typeName)
    {
        using Vector2 = TVector2<T>;
        using Vector3 = TVector3<T>;
        using Vector4 = TVector4<T>;

        const auto toString2 = [](const Vector2& v) { return "[" + std::to_string(v.x) + ", " + std::to_string(v.y) + "]"; };
        const auto toString3 = [](const Vector3& v) {
            return "[" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z) + "]";
        };
        const auto toString4 = [](const Vector4& v) {
            return "[" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " +
                std::to_string(v.z) + ", " + std::to_string(v.w) + "]";
        };

        std::string vec2Name = typeName + "2";
        pybind11::class_<Vector2>(m, vec2Name.c_str())
            .def(pybind11::init<>())
            .def(pybind11::init<T>(), pybind11::arg("scalar"))
            .def(pybind11::init<T, T>(), pybind11::arg("x"), pybind11::arg("y"))
            .def(pybind11::self + pybind11::self)
            .def(pybind11::self - pybind11::self)
            .def(pybind11::self * pybind11::self)
            .def(pybind11::self / pybind11::self)
            .def(pybind11::self * T())
            .def(T() * pybind11::self)
            .def(pybind11::self == pybind11::self)
            .def(pybind11::self != pybind11::self)
            .def("__str__", toString2)
            .def("__repr__", toString2)
            .def_readwrite("x", &Vector2::x)
            .def_readwrite("y", &Vector2::y);

        std::string vec3Name = typeName + "3";
        pybind11::class_<Vector3>(m, vec3Name.c_str())
            .def(pybind11::init<>())
            .def(pybind11::init<T>(), pybind11::arg("scalar"))
            .def(pybind11::init<T, T, T>(), pybind11::arg("x"), pybind11::arg("y"), pybind11::arg("z"))
            .def(pybind11::init<Vector2, T>(), pybind11::arg("xy"), pybind11::arg("z"))
            .def(pybind11::init<T, Vector2>(), pybind11::arg("x"), pybind11::arg("yz"))
            .def(pybind11::self + pybind11::self)
            .def(pybind11::self - pybind11::self)
            .def(pybind11::self * pybind11::self)
            .def(pybind11::self / pybind11::self)
            .def(pybind11::self * T())
            .def(T() * pybind11::self)
            .def(pybind11::self == pybind11::self)
            .def(pybind11::self != pybind11::self)
            .def("__str__", toString3)
            .def("__repr__", toString3)
            .def_readwrite("x", &Vector3::x)
            .def_readwrite("y", &Vector3::y)
            .def_readwrite("z", &Vector3::z);

        std::string vec4Name = typeName + "4";
        pybind11::class_<Vector4>(m, vec4Name.c_str())
            .def(pybind11::init<>())
            .def(pybind11::init<T>(), pybind11::arg("scalar"))
            .def(pybind11::init<T, T, T, T>(), pybind11::arg("x"), pybind11::arg("y"), pybind11::arg("z"), pybind11::arg("w"))
            .def(pybind11::init<Vector2, Vector2>(), pybind11::arg("xy"), pybind11::arg("zw"))
            .def(pybind11::init<Vector3, T>(), pybind11::arg("xyz"), pybind11::arg("w"))
            .def(pybind11::init<T, Vector3>(), pybind11::arg("x"), pybind11::arg("yzw"))
            .def(pybind11::self + pybind11::self)
            .def(pybind11::self - pybind11::self)
            .def(pybind11::self * pybind11::self)
            .def(pybind11::self / pybind11::self)
            .def(pybind11::self * T())
            .def(T() * pybind11::self)
            .def(pybind11::self == pybind11::self)
            .def(pybind11::self != pybind11::self)
            .def("__str__", toString4)
            .def("__repr__", toString4)
            .def_readwrite("x", &Vector4::x)
            .def_readwrite("y", &Vector4::y)
            .def_readwrite("z", &Vector4::z)
            .def_readwrite("w", &Vector4::w);
    }

    template <typename T>
    void bindMatrix(pybind11::module_& m, const std::string& typeName)
    {
        using Vector3 = TVector3<T>;
        using Vector4 = TVector4<T>;
        using Matrix3 = TMatrix3<T>;
        using Matrix4 = TMatrix4<T>;

        std::string mat3Name = typeName + "3x3";
        pybind11::class_<Matrix3>(m, mat3Name.c_str())
            .def(pybind11::init<>())
            .def(pybind11::init<T>(), pybind11::arg("scalar"))
            .def(pybind11::self * pybind11::self)
            .def(pybind11::self * T())
            .def(T() * pybind11::self)
            .def(pybind11::self * Vector3())
            .def(Vector3() * pybind11::self)
            .def("__getitem__",
                [](const Matrix3& m, std::pair<int, int> i) {
                    if (i.first >= 3 || i.second >= 3) throw pybind11::index_error();
                    return m[i.first][i.second];
                }
            );

        std::string mat4Name = typeName + "4x4";
        pybind11::class_<Matrix4>(m, mat4Name.c_str())
            .def(pybind11::init<>())
            .def(pybind11::init<T>(), pybind11::arg("scalar"))
            .def(pybind11::self * pybind11::self)
            .def(pybind11::self * T())
            .def(T() * pybind11::self)
            .def(pybind11::self * Vector4())
            .def(Vector4() * pybind11::self)
            .def("__getitem__",
                [](const Matrix4& m, std::pair<int, int> i) {
                    if (i.first >= 4 || i.second >= 4) throw pybind11::index_error();
                    return m[i.first][i.second];
                }
            );
    }

    void bindQuaternion(pybind11::module& m)
    {
        pybind11::class_<Quaternion>(m, "Quaternion")
            .def(pybind11::init<>())
            .def(pybind11::init<float, float, float, float>(), pybind11::arg("w"), pybind11::arg("x"), pybind11::arg("y"), pybind11::arg("z"))
            .def_readwrite("w", &Quaternion::w)
            .def_readwrite("x", &Quaternion::x)
            .def_readwrite("y", &Quaternion::y)
            .def_readwrite("z", &Quaternion::z);
    }

    void bindMath(pybind11::module_& m)
    {
        bindVector<float>(m, "float");
        bindVector<double>(m, "double");
        bindVector<int>(m, "int");
        bindVector<uint32_t>(m, "uint");
        bindMatrix<float>(m, "float");
        bindMatrix<double>(m, "double");
        bindQuaternion(m);

        pybind11::class_<Boxf>(m, "Boxf")
            .def_property("min", [](const Boxf& box) { return box.getMin(); }, &Boxf::setMin)
            .def_property("max", [](const Boxf& box) { return box.getMax(); }, &Boxf::setMax)
            .def_property_readonly("center", [](const Boxf& box) { return box.getCenter(); })
            .def_property_readonly("extent", [](const Boxf& box) { return box.getExtent(); })
            .def_property_readonly("size", [](const Boxf& box) { return box.getSize(); });

        pybind11::class_<Spheref>(m, "Spheref")
            .def_property_readonly("center", [](const Spheref& sphere) { return sphere.getCenter(); })
            .def_property_readonly("radius", &Spheref::getRadius);
        pybind11::class_<Sphered>(m, "Sphered")
            .def_property_readonly("center", [](const Sphered& sphere) { return sphere.getCenter(); })
            .def_property_readonly("radius", &Sphered::getRadius);
    }

    void bindCore(pybind11::module_& m)
    {
        bindHString(m);
        bindGuid(m);
        bindMath(m);
    }

}
