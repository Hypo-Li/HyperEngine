#include "PyEngineRefs.h"
#include <Engine/Material/MaterialInstance.h>

namespace hyp::py
{
    namespace p = pybind11;
    using TemplateRef = Ref<MaterialTemplate, MaterialRef>;
    using InstanceRef = Ref<MaterialInstance, MaterialRef>;

    namespace
    {
        MaterialParameterValue parameterValue(p::handle value)
        {
            if (p::isinstance<p::bool_>(value)) return value.cast<bool>();
            if (p::isinstance<p::int_>(value)) return value.cast<int>();
            if (p::isinstance<p::float_>(value)) return value.cast<float>();
            if (p::isinstance<float2>(value)) return value.cast<float2>();
            if (p::isinstance<float3>(value)) return value.cast<float3>();
            if (p::isinstance<float4>(value)) return value.cast<float4>();
            std::optional<SampleState> sampler;
            p::handle object = value;
            if (p::isinstance<p::tuple>(value)) {
                auto tuple = p::reinterpret_borrow<p::tuple>(value);
                if (tuple.size() != 2) throw p::value_error("Expected (texture, SampleState or None).");
                object = tuple[0];
                sampler = tuple[1].cast<std::optional<SampleState>>();
            }
            if (!p::isinstance<ObjectRef>(object)) throw p::type_error("Unsupported material parameter value.");
            Object* target = resolveObject(object.cast<const ObjectRef&>().handle);
#define TEXTURE_VALUE(T) if (target->getClass()->isDerivedFrom(T::staticClass())) { auto* t = static_cast<T*>(target); return sampler ? MaterialParameterValue(t, *sampler) : MaterialParameterValue(t); }
            TEXTURE_VALUE(Texture2D)
            TEXTURE_VALUE(Texture2DArray)
            TEXTURE_VALUE(Texture3D)
            TEXTURE_VALUE(TextureCube)
#undef TEXTURE_VALUE
            if (!sampler && target->getClass()->isDerivedFrom(Font::staticClass())) return static_cast<Font*>(target);
            throw p::type_error("Expected a texture or font.");
        }

        p::object pythonValue(const MaterialParameterValue& value)
        {
            switch (value.getType()) {
#define VALUE_CASE(E, T) case MaterialParameterType::E: return p::cast(value.get<T>());
                VALUE_CASE(Bool, bool) VALUE_CASE(Int, int) VALUE_CASE(Float, float)
                VALUE_CASE(Float2, float2) VALUE_CASE(Float3, float3) VALUE_CASE(Float4, float4)
#undef VALUE_CASE
#define TEXTURE_CASE(E, T) case MaterialParameterType::E: { const auto& v = value.get<T>(); return p::make_tuple(wrapObject(v.texture), p::cast(v.sampleStateOverride)); }
                TEXTURE_CASE(Texture_2D, SampledTexture2D)
                TEXTURE_CASE(Texture_2D_Array, SampledTexture2DArray)
                TEXTURE_CASE(Texture_3D, SampledTexture3D)
                TEXTURE_CASE(Texture_Cube, SampledTextureCube)
#undef TEXTURE_CASE
                case MaterialParameterType::Font: return wrapObject(value.get<SampledFont>().font);
                default: throw std::runtime_error("Unknown parameter type.");
            }
        }

        uint32_t parameterIndex(const MaterialTemplate& target, p::handle index)
        {
            int64_t i = p::isinstance<p::str>(index) ? target.getParameterIndex(index.cast<HString>()) : index.cast<int64_t>();
            if (i < 0 || static_cast<uint64_t>(i) >= target.getParameterCount()) throw p::index_error("Parameter not found.");
            return static_cast<uint32_t>(i);
        }

        uint32_t instanceIndex(const MaterialInstance& target, p::handle index)
        {
            if (!target.getTemplate()) throw p::value_error("Material instance has no template.");
            return parameterIndex(*target.getTemplate(), index);
        }
    }

    void bindMaterials(p::module_& m)
    {
#define ENUM_BEGIN(T) p::enum_<T>(m, #T)
#define ENUM_VALUE(T, V) .value(#V, T::V)
        ENUM_BEGIN(MaterialDomain) ENUM_VALUE(MaterialDomain, Surface) ENUM_VALUE(MaterialDomain, Decal) ENUM_VALUE(MaterialDomain, Volume) ENUM_VALUE(MaterialDomain, Post_Process) ENUM_VALUE(MaterialDomain, User_Interface) ENUM_VALUE(MaterialDomain, Sky);
        ENUM_BEGIN(MaterialUsage) ENUM_VALUE(MaterialUsage, Default) ENUM_VALUE(MaterialUsage, Spline_Mesh) ENUM_VALUE(MaterialUsage, Globe) ENUM_VALUE(MaterialUsage, Volumetric_Cloud);
        ENUM_BEGIN(BlendMode) ENUM_VALUE(BlendMode, Opaque) ENUM_VALUE(BlendMode, Masked) ENUM_VALUE(BlendMode, Translucent) ENUM_VALUE(BlendMode, Additive) ENUM_VALUE(BlendMode, Multiply);
        ENUM_BEGIN(ShadingModel) ENUM_VALUE(ShadingModel, Unlit) ENUM_VALUE(ShadingModel, Standard) ENUM_VALUE(ShadingModel, Clear_Coat) ENUM_VALUE(ShadingModel, Sheen) ENUM_VALUE(ShadingModel, From_Material);
        p::enum_<DecalWriteFlags>(m, "DecalWriteFlags", p::arithmetic()) ENUM_VALUE(DecalWriteFlags, None) ENUM_VALUE(DecalWriteFlags, Base_Color) ENUM_VALUE(DecalWriteFlags, Normal) ENUM_VALUE(DecalWriteFlags, Metallic_Roughness_Specular) ENUM_VALUE(DecalWriteFlags, Emissive)
            .def("__or__", [](DecalWriteFlags a, DecalWriteFlags b) { return a | b; }, p::is_operator())
            .def("__and__", [](DecalWriteFlags a, DecalWriteFlags b) { return a & b; }, p::is_operator());
        ENUM_BEGIN(DerivativeMode) ENUM_VALUE(DerivativeMode, Automatic) ENUM_VALUE(DerivativeMode, Analytic) ENUM_VALUE(DerivativeMode, Implicit);
        ENUM_BEGIN(MaterialParameterType) ENUM_VALUE(MaterialParameterType, Bool) ENUM_VALUE(MaterialParameterType, Int) ENUM_VALUE(MaterialParameterType, Float) ENUM_VALUE(MaterialParameterType, Float2) ENUM_VALUE(MaterialParameterType, Float3) ENUM_VALUE(MaterialParameterType, Float4) ENUM_VALUE(MaterialParameterType, Texture_2D) ENUM_VALUE(MaterialParameterType, Texture_2D_Array) ENUM_VALUE(MaterialParameterType, Texture_3D) ENUM_VALUE(MaterialParameterType, Texture_Cube) ENUM_VALUE(MaterialParameterType, Font);
        ENUM_BEGIN(Filter) ENUM_VALUE(Filter, Point) ENUM_VALUE(Filter, Bilinear) ENUM_VALUE(Filter, Trilinear) ENUM_VALUE(Filter, Anisotropic) ENUM_VALUE(Filter, Global);
        ENUM_BEGIN(AddressMode) ENUM_VALUE(AddressMode, Repeat) ENUM_VALUE(AddressMode, Clamp) ENUM_VALUE(AddressMode, Mirror);
#undef ENUM_BEGIN
#undef ENUM_VALUE
        p::class_<SampleState>(m, "SampleState").def(p::init<>())
            .def_readwrite("filter", &SampleState::filter).def_readwrite("address_mode_u", &SampleState::addressModeU)
            .def_readwrite("address_mode_v", &SampleState::addressModeV).def_readwrite("address_mode_w", &SampleState::addressModeW);
        bindObjectClass<Texture2D>(m, "Texture2D"); bindObjectClass<Texture2DArray>(m, "Texture2DArray");
        bindObjectClass<Texture3D>(m, "Texture3D"); bindObjectClass<TextureCube>(m, "TextureCube");
        bindObjectClass<Font>(m, "Font"); bindObjectClass<MaterialFunctionLibrary>(m, "MaterialFunctionLibrary");
        auto t = bindObjectClass<MaterialTemplate, MaterialRef>(m, "MaterialTemplate");
#define PROP(N, G, S) t.def_property(N, [](const TemplateRef& r) { return r.get().G(); }, [](const TemplateRef& r, decltype(r.get().G()) v) { r.get().S(v); });
        PROP("material_domain", getMaterialDomain, setMaterialDomain)
        PROP("material_usage", getMaterialUsage, setMaterialUsage)
        PROP("blend_mode", getBlendMode, setBlendMode)
        PROP("alpha_cutoff", getAlphaCutoff, setAlphaCutoff)
        PROP("dither_opacity_mask", isDitherOpacityMask, setDitherOpacityMask)
        PROP("shading_model", getShadingModel, setShadingModel)
        PROP("double_sided", isDoubleSided, setDoubleSided)
        PROP("tangent_space_normal", isTangentSpaceNormal, setTangentSpaceNormal)
        PROP("anisotropic", isAnisotropic, setAnisotropic)
        PROP("decal_write_flags", getDecalWriteFlags, setDecalWriteFlags)
        PROP("derivative_mode", getDerivativeMode, setDerivativeMode)
        PROP("material_source", getMaterialSource, setMaterialSource)
        PROP("vertex_position_offset_source", getVertexPositionOffsetSource, setVertexPositionOffsetSource)
#undef PROP
        t.def_property_readonly("is_time_dependent", [](const TemplateRef& r) { return r.get().isTimeDependent(); })
         .def_property_readonly("requires_implicit_derivatives", [](const TemplateRef& r) { return r.get().requiresImplicitDerivatives(); })
         .def_property_readonly("has_vertex_position_offset", [](const TemplateRef& r) { return r.get().hasVertexPositionOffset(); })
         .def_property_readonly("parameter_count", [](const TemplateRef& r) { return r.get().getParameterCount(); })
         .def_property_readonly("dirty_flags", [](const TemplateRef& r) { return static_cast<uint8_t>(r.get().getDirtyFlags()); })
         .def_property_readonly("parameter_groups", [](const TemplateRef& r) { auto s = r.get().getParameterGroups(); return std::vector<HString>(s.begin(), s.end()); })
         .def_property_readonly("material_function_libraries", [](const TemplateRef& r) { p::list out; for (auto* v : r.get().getMaterialFunctionLibraries()) out.append(wrapObject(v)); return out; })
         .def("add_parameter", [](const TemplateRef& r, HString name, p::object v, HString group) { return r.get().addParameter(name, parameterValue(v), group); }, p::arg("name"), p::arg("default_value"), p::arg("group") = "")
         .def("get_parameter_name", [](const TemplateRef& r, p::object i) { return r.get().getParameterName(parameterIndex(r.get(), i)); })
         .def("get_parameter_index", [](const TemplateRef& r, HString n) -> p::object { auto i = r.get().getParameterIndex(n); return i < r.get().getParameterCount() ? p::cast(i) : p::none(); })
         .def("remove_parameter", [](const TemplateRef& r, p::object i) { r.get().removeParameter(parameterIndex(r.get(), i)); })
         .def("get_parameter_default_value", [](const TemplateRef& r, p::object i) { return pythonValue(*r.get().getParameterDefaultValue(parameterIndex(r.get(), i))); })
         .def("set_parameter_default_value", [](const TemplateRef& r, p::object i, p::object v) { return r.get().setParameterDefaultValue(parameterIndex(r.get(), i), parameterValue(v)); })
         .def("swap_parameters", [](const TemplateRef& r, uint32_t a, uint32_t b) { return r.get().swapParameters(a, b); })
         .def("add_parameter_group", [](const TemplateRef& r, HString n) { return r.get().addParameterGroup(n); })
         .def("remove_parameter_group", [](const TemplateRef& r, HString n) { r.get().removeParameterGroup(n); })
         .def("rename_parameter_group", [](const TemplateRef& r, HString a, HString b) { return r.get().renameParameterGroup(a, b); })
         .def("swap_parameter_groups", [](const TemplateRef& r, uint32_t a, uint32_t b) { return r.get().swapParameterGroups(a, b); })
         .def("set_parameter_group", [](const TemplateRef& r, HString n, HString g) { return r.get().setParameterGroup(n, g); })
         .def("add_private_texture", [](const TemplateRef& r, HString n, p::object v, std::optional<SampleState> s) {
             auto& x = v.cast<const ObjectRef&>(); Object* o = resolveObject(x.handle);
#define ADD_TEXTURE(T) if (o->getClass()->isDerivedFrom(T::staticClass())) return r.get().addPrivateTexture(n, static_cast<T*>(o), s);
             ADD_TEXTURE(Texture2D) ADD_TEXTURE(Texture2DArray) ADD_TEXTURE(Texture3D) ADD_TEXTURE(TextureCube)
#undef ADD_TEXTURE
             throw p::type_error("Expected a texture.");
         }, p::arg("name"), p::arg("texture"), p::arg("sample_state") = p::none())
         .def("get_private_texture_index", [](const TemplateRef& r, HString n) -> p::object { auto i = r.get().getPrivateTextureIndex(n); return i < r.get().getPrivateTextures().size() ? p::cast(i) : p::none(); })
         .def("set_private_texture_value", [](const TemplateRef& r, p::object n, p::object v) { auto value = parameterValue(v); return p::isinstance<p::str>(n) ? r.get().setPrivateTextureValue(n.cast<HString>(), value) : r.get().setPrivateTextureValue(n.cast<uint32_t>(), value); })
         .def("remove_private_texture", [](const TemplateRef& r, p::object n) { if (p::isinstance<p::str>(n)) r.get().removePrivateTexture(n.cast<HString>()); else r.get().removePrivateTexture(n.cast<uint32_t>()); })
         .def("add_material_function_library", [](const TemplateRef& r, const Ref<MaterialFunctionLibrary>& v) { return r.get().addMaterialFunctionLibrary(&v.get()); })
         .def("remove_material_function_library", [](const TemplateRef& r, const Ref<MaterialFunctionLibrary>& v) { r.get().removeMaterialFunctionLibrary(&v.get()); })
         .def("can_add_material_function_library", [](const TemplateRef& r, const Ref<MaterialFunctionLibrary>& v) { return r.get().canAddMaterialFunctionLibrary(&v.get()); })
         .def("apply", [](const TemplateRef& r) { r.get().apply(); });
        auto i = bindObjectClass<MaterialInstance, MaterialRef>(m, "MaterialInstance");
        i.def_property("template", [](const InstanceRef& r) { return wrapObject(r.get().getTemplate()); }, [](const InstanceRef& r, p::object v) { r.get().setTemplate(v.is_none() ? nullptr : &v.cast<const TemplateRef&>().get()); })
         .def("set_parameter_overridden_value", [](const InstanceRef& r, p::object n, p::object v) { return r.get().setParameterOverriddenValue(instanceIndex(r.get(), n), parameterValue(v)); })
         .def("set_parameter_override_enabled", [](const InstanceRef& r, p::object n, bool v) { r.get().setParameterOverrideEnabled(instanceIndex(r.get(), n), v); })
         .def("get_parameter_override", [](const InstanceRef& r, p::object n) -> p::object { auto* o = r.get().getParameterOverride(instanceIndex(r.get(), n)); if (!o) return p::none(); p::dict d; d["name"] = p::cast(o->name); d["enabled"] = o->enabled; d["value"] = o->value ? pythonValue(*o->value) : p::none(); return std::move(d); })
         .def("get_parameter_effective_value", [](const InstanceRef& r, p::object n) -> p::object { auto v = r.get().getParameterEffectiveValue(instanceIndex(r.get(), n)); return v ? pythonValue(*v) : p::none(); });
#define IPROP(N, G, S, T) i.def_property(N, [](const InstanceRef& r) { return r.get().G(); }, [](const InstanceRef& r, std::optional<T> v) { r.get().S(v); });
        IPROP("alpha_cutoff_override", getAlphaCutoffOverride, setAlphaCutoffOverride, float)
        IPROP("double_sided_override", getDoubleSidedOverride, setDoubleSidedOverride, bool)
#undef IPROP
        i.def_property_readonly("effective_blend_mode", [](const InstanceRef& r) {
            const auto* materialTemplate = r.get().getTemplate();
            return materialTemplate ? materialTemplate->getBlendMode() : BlendMode::Opaque;
        })
         .def_property_readonly("effective_alpha_cutoff", [](const InstanceRef& r) { return r.get().getEffectiveAlphaCutoff(); })
         .def_property_readonly("effective_double_sided", [](const InstanceRef& r) { return r.get().getEffectiveDoubleSided(); });
    }
}
