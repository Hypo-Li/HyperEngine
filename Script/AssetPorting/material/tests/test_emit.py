import contextlib
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import emit
import graph_ir
import library
import mgx
import plan
from rules import Rulebook
from test_pipeline import bridge_graph, expression, pin, source
from test_scaffold import MATERIAL_DEFAULTS, TEXTURE_OUTPUTS

RULEBOOK = Rulebook.load_default()
_PREFIX = "/Script/Engine.MaterialExpression"
CLASS_DEFAULTS = {
    _PREFIX + "TextureCoordinate": {"CoordinateIndex": 0, "UTiling": 1, "VTiling": 1, "UnMirrorU": False, "UnMirrorV": False},
    _PREFIX + "ScalarParameter": {"ParameterName": "Param", "DefaultValue": 0, "Group": "None", "SortPriority": 32},
    _PREFIX + "StaticBoolParameter": {"ParameterName": "Param", "DefaultValue": False, "Group": "None", "SortPriority": 32},
    _PREFIX + "StaticSwitchParameter": {"ParameterName": "Param", "DefaultValue": False, "Group": "None", "SortPriority": 32},
    _PREFIX + "TextureSampleParameter2D": {"ParameterName": "None", "Group": "None", "SortPriority": 32, "SamplerType": "SAMPLERTYPE_Color",
                                           "MipValueMode": "TMVM_None", "SamplerSource": "SSM_FromTextureAsset"},
    _PREFIX + "TextureSample": {"SamplerType": "SAMPLERTYPE_Color", "MipValueMode": "TMVM_None", "SamplerSource": "SSM_FromTextureAsset"},
    _PREFIX + "Constant": {"R": 0},
    _PREFIX + "Constant3Vector": {"Constant": [0, 0, 0, 0]},
    _PREFIX + "ComponentMask": {"R": False, "G": False, "B": False, "A": False},
    _PREFIX + "FunctionInput": {"InputName": "Input", "InputType": "FunctionInput_Vector3", "bUsePreviewValueAsDefault": False},
    _PREFIX + "FunctionOutput": {"OutputName": "Result"},
    _PREFIX + "If": {"EqualsThreshold": 9.999999747378752e-06, "ConstB": 0},
    _PREFIX + "SphereMask": {"AttenuationRadius": 256, "HardnessPercent": 100},
    _PREFIX + "Sine": {"Period": 1},
    _PREFIX + "Custom": {"OutputType": "CMOT_Float3", "Code": "float3(1, 1, 1)"},
    _PREFIX + "ViewProperty": {"Property": "MEVP_FieldOfView"},
    _PREFIX + "LocalPosition": {"LocalOrigin": "Instance", "IncludedOffsets": "IncludeOffsets"},
}
BASE = "/Game/T/T_Base.T_Base"
FUNCTION = "/Game/F/MF_Two.MF_Two"
USES = "/Game/F/MF_Uses.MF_Uses"
REQUIRED = "/Game/F/MF_Required.MF_Required"


def graph(expressions, outputs=None, owner="/Game/M.M", **extra):
    kind = {} if owner == "/Game/M.M" else {"owner_class": "/Script/Engine.MaterialFunction"}
    return bridge_graph(expressions, outputs=outputs, owner=owner, classDefaults=CLASS_DEFAULTS, **kind, **extra)


def build(expressions, outputs, functions=None):
    material = graph(expressions, outputs, materialDefaults=dict(MATERIAL_DEFAULTS))
    parent = tempfile.mkdtemp()
    directory = os.path.join(parent, "M")
    graph_ir.write_export(directory, graph_ir.build_raw(material), {path: graph_ir.build_raw(bridge) for path, bridge in (functions or {}).items()},
                          {"owner": "/Game/M.M"})
    return graph_ir.load_export(directory), os.path.join(parent, library.LIBRARY_DIRECTORY)


def drafts_of(expressions, outputs, functions=None, library_directory=None):
    export, default_library = build(expressions, outputs, functions)
    return emit.emit_export(export, RULEBOOK, library_directory or default_library)


def material(expressions, outputs, functions=None):
    return drafts_of(expressions, outputs, functions)[0][graph_ir.MATERIAL_LABEL].text


def node(name, inputs=(), **properties):
    return expression(name, inputs, properties=properties)


def one_node(class_name, inputs=(), outputs=("",), pins_from=(), **properties):
    """A material whose Roughness is one node of the given class fed by Constant nodes named after `pins_from`."""
    expressions = [expression("Constant_0", properties={"R": 2.0}), expression("Constant_1", properties={"R": 3.0}),
                   expression(f"{class_name}_9", inputs, outputs=outputs, properties=properties)]
    return material(expressions, {"Roughness": source(f"{class_name}_9")})


class CamelTest(unittest.TestCase):
    def test_ue_names_become_lower_camel_case(self):
        cases = {"Multiply_3": "multiply3", "UVs": "uvs", "HQEdgeComparison": "hqEdgeComparison", "BaseColor": "baseColor",
                 "TPTangent": "tpTangent", "ScaleXYZ": "scaleXYZ", "R": "r", "Result_Signed": "resultSigned"}
        for name, expected in cases.items():
            self.assertEqual(emit.camel(name), expected, name)

    def test_names_that_would_be_types_or_keywords_get_a_suffix(self):
        self.assertEqual(emit.camel("Vector"), "vectorValue")
        self.assertEqual(emit.camel("Float2"), "float2Value")


class NumberTest(unittest.TestCase):
    def test_floats_use_the_fewest_digits_that_survive_a_32_bit_float(self):
        self.assertEqual(emit.number(0.014999999664723873), "0.015")
        self.assertEqual(emit.number(8), "8.0")
        self.assertEqual(emit.number(-0.5), "-0.5")
        self.assertEqual(emit.number(9.999999747378752e-06), "1e-05")
        self.assertEqual(emit.number(1.2000000476837158), "1.2")

    def test_open_points_are_counted_once_per_cause(self):
        text = "a\n// TODO(mgx): x\nlet y = /*TODO(mgx): x*/0.0;\nlet z = /*TODO(mgx): w*/0.0;\n// TODO(mgx): v\n"
        self.assertEqual(emit.count_todos(text), 3)


class MaterialDraftTest(unittest.TestCase):
    def test_volume_periodic_time_uses_wrap_count(self):
        defaults = dict(MATERIAL_DEFAULTS, MaterialDomain="MD_Volume")
        material_graph = graph([expression("Time_0", properties={"Period": 9999999, "bOverride_Period": True, "bIgnorePause": False})],
                               {"EmissiveColor": source("Time_0")}, materialDefaults=defaults)
        parent = tempfile.mkdtemp()
        directory = os.path.join(parent, "M")
        graph_ir.write_export(directory, graph_ir.build_raw(material_graph), {}, {"owner": "/Game/M.M"})
        export = graph_ir.load_export(directory)
        drafts, _ = emit.emit_export(export, RULEBOOK, os.path.join(parent, library.LIBRARY_DIRECTORY))
        self.assertIn("mi.timeWrapCount", drafts[graph_ir.MATERIAL_LABEL].text)
        self.assertIn("9999999.0", drafts[graph_ir.MATERIAL_LABEL].text)

    def test_cloud_sample_attribute_converts_distance_to_ue_centimeters(self):
        defaults = dict(MATERIAL_DEFAULTS, MaterialDomain="MD_Volume")
        material_graph = graph([expression("CloudSampleAttribute_0", outputs=("Altitude", "AltitudeInLayer", "NormAltitudeInLayer", "ShadowSampleDistance"))],
                               {"EmissiveColor": source("CloudSampleAttribute_0", "AltitudeInLayer", 1)}, materialDefaults=defaults)
        parent = tempfile.mkdtemp()
        directory = os.path.join(parent, "M")
        graph_ir.write_export(directory, graph_ir.build_raw(material_graph), {}, {"owner": "/Game/M.M"})
        export = graph_ir.load_export(directory)
        drafts, _ = emit.emit_export(export, RULEBOOK, os.path.join(parent, library.LIBRARY_DIRECTORY))
        self.assertIn("mi.cloudAltitudeInLayerKm * 100000.0", drafts[graph_ir.MATERIAL_LABEL].text)

    @staticmethod
    def expressions():
        return [
            expression("TextureCoordinate_0"),
            expression("ScalarParameter_1", properties={"ParameterName": "Strength", "DefaultValue": 0.5}),
            expression("TextureSampleParameter2D_2", [pin(0, "Coordinates", source=source("TextureCoordinate_0"))],
                       outputs=TEXTURE_OUTPUTS, properties={"ParameterName": "Base Map", "Texture": BASE}),
            expression("Multiply_3", [pin(0, "A", source=source("TextureSampleParameter2D_2", "RGB", 0, swizzle="rgb")),
                                      pin(1, "B", source=source("ScalarParameter_1"))]),
            expression("Constant3Vector_4", outputs=("", "", "", ""), properties={"Constant": [1, 0.5, 0.25, 0]}),
            expression("LinearInterpolate_5", [pin(0, "A", source=source("Multiply_3")),
                                               pin(1, "B", source=source("Constant3Vector_4")),
                                               pin(2, "Alpha", default={"property": "ConstAlpha", "value": 0.5})]),
            expression("ComponentMask_6", [pin(0, "Input", source=source("LinearInterpolate_5"))], properties={"R": True, "G": True}),
            expression("AppendVector_7", [pin(0, "A", source=source("ComponentMask_6")), pin(1, "B", source=source("ScalarParameter_1"))]),
        ]

    def text(self):
        return material(self.expressions(), {"BaseColor": source("AppendVector_7"), "Roughness": source("ScalarParameter_1")})

    def test_nodes_become_typed_locals_in_dependency_order(self):
        text = self.text()
        lines = [line.strip() for line in text.splitlines()]
        expected = [
            "float4 textureSampleParameter2D2 = BaseMapTexture.Sample(BaseMapSampler, mi.texCoords[0]);",
            "float3 multiply3 = textureSampleParameter2D2.rgb * Strength;",
            "float3 linearInterpolate5 = lerp(multiply3, float3(1.0, 0.5, 0.25), 0.5);",
            "float2 componentMask6 = linearInterpolate5.rg;",
            "float3 appendVector7 = float3(componentMask6, Strength);",
            "mo.baseColor = appendVector7;",
            "mo.roughness = Strength;",
        ]
        positions = [lines.index(line) for line in expected]
        self.assertEqual(positions, sorted(positions))
        self.assertIn("void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)", text)
        self.assertNotIn(emit.TODO, text)

    def test_a_swizzle_that_changes_nothing_is_not_written(self):
        text = self.text()
        self.assertNotIn(".rgb.rgb", text)
        self.assertNotIn("Strength.r", text)

    def test_nodes_that_only_pass_a_value_on_have_no_line(self):
        expressions = [expression("Constant_0", properties={"R": 2.0}),
                       expression("Reroute_1", [pin(0, "Input", source=source("Constant_0"))]),
                       expression("Multiply_2", [pin(0, "A", source=source("Reroute_1")), pin(1, "B", source=source("Reroute_1"))])]
        text = material(expressions, {"Roughness": source("Multiply_2")})
        self.assertIn("float multiply2 = 2.0 * 2.0;", text)
        self.assertNotIn("Reroute_1", text)

    def test_a_bool_in_a_numeric_node_is_converted(self):
        expressions = [expression("Constant_0", properties={"R": 2.0}), expression("IsFirstPerson_1"),
                       expression("LinearInterpolate_2", [pin(0, "A", source=source("Constant_0")), pin(1, "B", source=source("Constant_0")),
                                                          pin(2, "Alpha", source=source("IsFirstPerson_1"))])]
        self.assertIn("lerp(2.0, 2.0, float(false))", material(expressions, {"Roughness": source("LinearInterpolate_2")}))

    def test_a_static_switch_is_a_ternary_on_the_parameter_and_noted(self):
        expressions = [expression("Constant_0", properties={"R": 2.0}), expression("Constant_1", properties={"R": 3.0}),
                       expression("StaticSwitchParameter_2", [pin(0, "A", source=source("Constant_0")), pin(1, "B", source=source("Constant_1"))],
                                  properties={"ParameterName": "Use Two"})]
        text = material(expressions, {"Roughness": source("StaticSwitchParameter_2")})
        self.assertIn("float staticSwitchParameter2 = UseTwo ? 2.0 : 3.0;", text)
        self.assertIn(emit.NOTE, text)

    def test_a_normal_map_is_unpacked_and_its_alpha_is_refused(self):
        expressions = [expression("TextureCoordinate_0"),
                       expression("TextureSampleParameter2D_1", [pin(0, "Coordinates", source=source("TextureCoordinate_0"))], outputs=TEXTURE_OUTPUTS,
                                  properties={"ParameterName": "Normal Map", "Texture": BASE, "SamplerType": "SAMPLERTYPE_Normal"})]
        text = material(expressions, {"Normal": source("TextureSampleParameter2D_1", "RGB", 0, swizzle="rgb"),
                                      "Roughness": source("TextureSampleParameter2D_1", "A", 4)})
        self.assertIn("float3 textureSampleParameter2D1 = Material::unpackNormal(NormalMapTexture.Sample(NormalMapSampler, mi.texCoords[0]).xy);", text)
        self.assertIn("mo.normal = textureSampleParameter2D1;", text)
        self.assertIn("alpha of a normal map", text)

    def test_the_tiling_of_a_texture_coordinate_is_applied(self):
        expressions = [expression("TextureCoordinate_0", properties={"UTiling": 2, "VTiling": 4}),
                       expression("ComponentMask_1", [pin(0, "Input", source=source("TextureCoordinate_0"))], properties={"R": True})]
        self.assertIn("float componentMask1 = (mi.texCoords[0] * float2(2.0, 4.0)).r;", material(expressions, {"Roughness": source("ComponentMask_1")}))


class NodeFormulaTest(unittest.TestCase):
    def test_if_with_and_without_an_equals_branch(self):
        pins = [pin(0, "A", source=source("Constant_0")), pin(1, "B", source=source("Constant_1")),
                pin(2, "AGreaterThanB", source=source("Constant_0")), pin(4, "ALessThanB", source=source("Constant_1"))]
        text = one_node("If", pins + [pin(3, "AEqualsB", implicit=True, required=False)])
        self.assertIn("float if9 = select(2.0 >= 3.0, 2.0, 3.0);", text)
        text = one_node("If", pins + [pin(3, "AEqualsB", source=source("Constant_1"))])
        self.assertIn("select(abs(2.0 - 3.0) > 1e-05, select(2.0 >= 3.0, 2.0, 3.0), 3.0)", text)

    def test_sphere_mask_follows_ues_formula(self):
        pins = [pin(0, "A", source=source("Constant_0")), pin(1, "B", source=source("Constant_1")),
                pin(2, "Radius", default={"property": "AttenuationRadius", "value": 0.5}),
                pin(3, "Hardness", default={"property": "HardnessPercent", "value": 100})]
        text = one_node("SphereMask", pins, AttenuationRadius=0.5, HardnessPercent=100)
        self.assertIn("float sphereMask9 = saturate((1.0 - abs(2.0 - 3.0) * (2.0)) * (1e+05));", text)

    def test_sine_uses_the_period(self):
        text = one_node("Sine", [pin(0, "Input", source=source("Constant_0"))])
        self.assertRegex(text, r"float sine9 = sin\(2\.0 \* 6\.28318\d*\);")
        text = one_node("Sine", [pin(0, "Input", source=source("Constant_0"))], Period=0)
        self.assertIn("float sine9 = sin(2.0);", text)

    def test_append_vector_needs_known_widths(self):
        text = one_node("AppendVector", [pin(0, "A", source=source("Constant_0")), pin(1, "B", source=source("Constant_1"))])
        self.assertIn("float2 appendVector9 = float2(2.0, 3.0);", text)

    def test_an_unknown_class_is_a_todo_and_is_still_referred_to_by_its_id(self):
        expressions = [expression("Frobnicate_0"), expression("Add_1", [pin(0, "A", source=source("Frobnicate_0")),
                                                                         pin(1, "B", default={"property": "ConstB", "value": 1.0})])]
        text = material(expressions, {"Roughness": source("Add_1")})
        self.assertIn("// TODO(mgx): Frobnicate_0 is a Frobnicate, which has no emit rule", text)
        self.assertIn("let add1 = frobnicate0 + 1.0;", text)

    def test_unsupported_property_values_are_todos(self):
        text = one_node("Clamp", [pin(0, "Input", source=source("Constant_0")), pin(1, "Min", default={"property": "MinDefault", "value": 0}),
                                  pin(2, "Max", default={"property": "MaxDefault", "value": 1})], ClampMode="CMODE_ClampMin")
        self.assertIn("ClampMode = CMODE_ClampMin is not supported", text)

    def test_a_custom_node_becomes_a_helper_with_its_code_and_a_todo(self):
        text = one_node("Custom", [pin(0, "A", source=source("Constant_0"))], Code="A * 2", OutputType="CMOT_Float1",
                        Inputs=[{"InputName": "A"}])
        self.assertIn("// TODO(mgx): Custom_9 is a Custom node", text)
        self.assertIn("float materialCustom9(float A)\n{\n    return A * 2;\n}", text)
        self.assertIn("float custom9 = materialCustom9(2.0);", text)

    def test_built_ins_map_to_material_input_fields(self):
        text = one_node("ScreenPosition", outputs=("ViewportUV", "PixelPosition"))
        self.assertNotIn(emit.TODO, text)
        expressions = [expression("ScreenPosition_0", outputs=("ViewportUV", "PixelPosition")),
                       expression("ComponentMask_1", [pin(0, "Input", source=source("ScreenPosition_0", "ViewportUV", 0))], properties={"R": True}),
                       expression("ComponentMask_2", [pin(0, "Input", source=source("ScreenPosition_0", "PixelPosition", 1))], properties={"G": True}),
                       expression("Add_3", [pin(0, "A", source=source("ComponentMask_1")), pin(1, "B", source=source("ComponentMask_2"))])]
        text = material(expressions, {"Roughness": source("Add_3")})
        self.assertIn("(mi.pixelPosition.xy / mi.viewportSize).r", text)
        self.assertIn("mi.pixelPosition.xy.g", text)

    def test_view_property_and_local_position_check_their_values(self):
        ok = material([expression("ViewProperty_0", outputs=("Property", "InvProperty"), properties={"Property": "MEVP_TemporalSampleIndex"}),
                       expression("Add_1", [pin(0, "A", source=source("ViewProperty_0", "Property", 0)),
                                            pin(1, "B", default={"property": "ConstB", "value": 1.0})])], {"Roughness": source("Add_1")})
        self.assertIn("float(mi.frameIndex % 8u) + 1.0", ok)
        bad = material([expression("ViewProperty_0", outputs=("Property", "InvProperty"), properties={"Property": "MEVP_ViewSize"}),
                        expression("Add_1", [pin(0, "A", source=source("ViewProperty_0", "Property", 0)),
                                             pin(1, "B", default={"property": "ConstB", "value": 1.0})])], {"Roughness": source("Add_1")})
        self.assertIn("MEVP_ViewSize is not supported", bad)


class FunctionDraftTest(unittest.TestCase):
    @staticmethod
    def two():
        return graph([
            expression("TextureCoordinate_9"),
            expression("FunctionInput_0", [pin(0, "Preview", default={"property": "PreviewValue", "value": [2, 0, 0, 1]})],
                       properties={"InputName": "Scale", "InputType": "FunctionInput_Scalar", "bUsePreviewValueAsDefault": True}),
            expression("FunctionInput_1", [pin(0, "Preview", source=source("TextureCoordinate_9", owner=FUNCTION))],
                       properties={"InputName": "UVs", "InputType": "FunctionInput_Vector2", "bUsePreviewValueAsDefault": True}),
            expression("Multiply_2", [pin(0, "A", source=source("FunctionInput_1", owner=FUNCTION)),
                                      pin(1, "B", source=source("FunctionInput_0", owner=FUNCTION))]),
            expression("FunctionOutput_3", [pin(0, "A", source=source("Multiply_2", owner=FUNCTION))], outputs=(), properties={"OutputName": "Out UV"}),
            expression("FunctionOutput_4", [pin(0, "A", source=source("FunctionInput_0", owner=FUNCTION))], outputs=(), properties={"OutputName": "Alpha"}),
        ], owner=FUNCTION)

    @staticmethod
    def uses():
        return graph([expression("TextureCoordinate_0"),
                      expression("FunctionOutput_1", [pin(0, "A", source=source("TextureCoordinate_0", owner=USES))], outputs=(),
                                 properties={"OutputName": "UV"})], owner=USES)

    @staticmethod
    def required():
        return graph([expression("FunctionInput_0", properties={"InputName": "Needed", "InputType": "FunctionInput_Scalar"}),
                      expression("FunctionOutput_1", [pin(0, "A", source=source("FunctionInput_0", owner=REQUIRED))], outputs=(),
                                 properties={"OutputName": "Value"})], owner=REQUIRED)

    def drafts(self, extra=(), extra_outputs=None):
        expressions = [
            expression("MaterialFunctionCall_0", [pin(0, "Scale (S)"), pin(1, "UVs (V2)")], outputs=("Out UV", "Alpha"), properties={"MaterialFunction": FUNCTION}),
            expression("MaterialFunctionCall_1", [], outputs=("UV",), properties={"MaterialFunction": USES}),
            expression("AppendVector_2", [pin(0, "A", source=source("MaterialFunctionCall_0", "Out UV", 0)),
                                          pin(1, "B", source=source("MaterialFunctionCall_0", "Alpha", 1))]),
            expression("Add_3", [pin(0, "A", source=source("MaterialFunctionCall_1")), pin(1, "B", source=source("MaterialFunctionCall_1"))]),
            *extra,
        ]
        return drafts_of(expressions, {"BaseColor": source("AppendVector_2"), "EmissiveColor": source("Add_3"), **(extra_outputs or {})},
                         {FUNCTION: self.two(), USES: self.uses(), REQUIRED: self.required()})[0]

    def test_a_function_with_several_outputs_returns_a_struct_named_after_them(self):
        text = self.drafts()[FUNCTION].text
        self.assertIn("// ue-function: /Game/F/MF_Two.MF_Two", text)
        self.assertIn("struct MF_TwoResult\n{\n    float alpha;\n    float2 outUV;\n};", text)
        self.assertIn("MF_TwoResult MF_Two(float scale, float2 uvs)", text)
        self.assertIn("result.outUV = multiply2;", text)
        self.assertNotIn(emit.TODO, text)

    def test_the_call_site_uses_the_callee_defaults_and_reads_struct_fields(self):
        text = self.drafts()[graph_ir.MATERIAL_LABEL].text
        self.assertIn("MF_TwoResult materialFunctionCall0 = MF_Two(2.0, mi.texCoords[0]);", text)
        self.assertIn("float3 appendVector2 = float3(materialFunctionCall0.outUV, materialFunctionCall0.alpha);", text)

    def test_a_function_that_reads_material_input_takes_it_and_its_callers_pass_it(self):
        drafts = self.drafts()
        self.assertIn("float2 MF_Uses(float2 texCoord0)", drafts[USES].text)
        self.assertIn("float2 materialFunctionCall1 = MF_Uses(mi.texCoords[0]);", drafts[graph_ir.MATERIAL_LABEL].text)

    def test_a_required_input_without_a_value_is_a_todo(self):
        text = self.drafts([expression("MaterialFunctionCall_7", [pin(0, "Needed (S)")], outputs=("Value",), properties={"MaterialFunction": REQUIRED}),
                            expression("Add_8", [pin(0, "A", source=source("MaterialFunctionCall_7")),
                                                 pin(1, "B", default={"property": "ConstB", "value": 1.0})])],
                           {"Roughness": source("Add_8")})
        self.assertIn("input 'Needed' of MF_Required is unconnected and has no default", text[graph_ir.MATERIAL_LABEL].text)

    def test_the_library_file_of_a_reused_function_must_take_the_same_arguments(self):
        export, directory = build([expression("MaterialFunctionCall_0", [pin(0, "Scale (S)"), pin(1, "UVs (V2)")], outputs=("Out UV", "Alpha"),
                                              properties={"MaterialFunction": FUNCTION}),
                                   expression("Add_1", [pin(0, "A", source=source("MaterialFunctionCall_0", "Alpha", 1)),
                                                        pin(1, "B", default={"property": "ConstB", "value": 1.0})])],
                                  {"Roughness": source("Add_1")}, {FUNCTION: self.two()})
        file = os.path.join(directory, *library.relative_file(FUNCTION).split("/"))
        os.makedirs(os.path.dirname(file))
        with open(file, "w", encoding="utf-8") as handle:
            handle.write(library.format_header(FUNCTION, library.semantic_hash(export.graphs[FUNCTION].data), "MF_Two")
                         + "\nstruct R { float a; };\nR MF_Two(float scale) { R r; r.a = scale; return r; }\n")
        text = emit.emit_export(export, RULEBOOK, directory)[0][graph_ir.MATERIAL_LABEL].text
        self.assertIn("the library file of MF_Two takes 1 parameters, this call passes 2", text)
        self.assertEqual(library.declared_arity(file, "MF_Two"), 1)

    def test_declared_arity_counts_a_texture_with_its_sampler_as_two(self):
        file = os.path.join(tempfile.mkdtemp(), "f.slang")
        with open(file, "w", encoding="utf-8") as handle:
            handle.write("// F(a, b)\nfloat F(MaterialInput mi, Texture2D<float4> t, SamplerState s, float2 uv) { return 0; }\n")
        self.assertEqual(library.declared_arity(file, "F"), 4)
        self.assertEqual(library.declared_arity(file, "Missing"), None)


class AttributeDraftTest(unittest.TestCase):
    def test_a_bundle_assigns_every_basic_field_and_both_opacity_pins_are_flagged(self):
        pins = [pin(0, "BaseColor", source=source("Constant_0")), pin(1, "Opacity", source=source("Constant_0")),
                pin(2, "OpacityMask", source=source("Constant_0"))]
        text = material([expression("Constant_0", properties={"R": 0.25}), expression("MakeMaterialAttributes_1", pins)],
                        {"MaterialAttributes": source("MakeMaterialAttributes_1")})
        self.assertIn("makeMaterialAttributes1.metallic = 0.0;", text)
        self.assertIn("makeMaterialAttributes1.occlusion = 1.0;", text)
        self.assertIn("both Opacity and OpacityMask are connected", text)
        self.assertIn("mo = makeMaterialAttributes1;", text)

    def test_break_reads_the_fields_of_the_bundle(self):
        make = expression("MakeMaterialAttributes_1", [pin(0, "BaseColor", source=source("Constant_0"))])
        names = ("BaseColor", "Metallic", "WorldPositionOffset")
        text = material([expression("Constant_0", properties={"R": 0.25}), make,
                         expression("BreakMaterialAttributes_2", [pin(0, "MaterialAttributes", source=source("MakeMaterialAttributes_1"))], outputs=names),
                         expression("Add_3", [pin(0, "A", source=source("BreakMaterialAttributes_2", "Metallic", 1)),
                                              pin(1, "B", source=source("BreakMaterialAttributes_2", "WorldPositionOffset", 2))])],
                        {"Roughness": source("Add_3")})
        self.assertIn("makeMaterialAttributes1.metallic", text)
        self.assertIn("attribute WorldPositionOffset has no MaterialOutput field", text)


class DraftFilesTest(unittest.TestCase):
    def setUp(self):
        self.export, self.library = build(
            [expression("MaterialFunctionCall_0", [], outputs=("UV",), properties={"MaterialFunction": USES}),
             expression("MaterialFunctionCall_1", [pin(0, "Needed (S)", default={"property": "x", "value": 1.0})], outputs=("Value",),
                        properties={"MaterialFunction": REQUIRED}),
             expression("Add_2", [pin(0, "A", source=source("MaterialFunctionCall_0")), pin(1, "B", source=source("MaterialFunctionCall_1"))])],
            {"Roughness": source("Add_2")},
            {USES: FunctionDraftTest.uses(), REQUIRED: FunctionDraftTest.required()})
        self.drafts, self.entries = emit.emit_export(self.export, RULEBOOK, self.library)

    def test_the_material_and_the_functions_the_library_lacks_are_written(self):
        directory = tempfile.mkdtemp()
        files, skipped = emit.write_drafts(self.export, self.drafts, self.entries, directory)
        self.assertEqual(sorted(item.relative for item in files), ["Functions/MF_Required.slang", "Functions/MF_Uses.slang", "Material.slang"])
        self.assertEqual(skipped, [])
        self.assertTrue(os.path.isfile(os.path.join(directory, "Material.slang")))

    def test_a_function_the_library_has_is_left_out_unless_asked(self):
        entry = next(item for item in self.entries if item.path == USES)
        os.makedirs(os.path.dirname(entry.file))
        with open(entry.file, "w", encoding="utf-8") as handle:
            handle.write(self.drafts[USES].text)
        _, entries = emit.emit_export(self.export, RULEBOOK, self.library)
        files, skipped = emit.write_drafts(self.export, self.drafts, entries, tempfile.mkdtemp())
        self.assertEqual(skipped, [USES])
        self.assertNotIn("Functions/MF_Uses.slang", [item.relative for item in files])
        files, _ = emit.write_drafts(self.export, self.drafts, entries, tempfile.mkdtemp(), include_reuse=True)
        self.assertIn("Functions/MF_Uses.slang", [item.relative for item in files])

    def test_install_writes_only_drafts_without_open_points_and_never_over_a_conflict(self):
        directory = tempfile.mkdtemp()
        required = next(item for item in self.entries if item.path == REQUIRED)
        os.makedirs(os.path.dirname(required.file))
        with open(required.file, "w", encoding="utf-8") as handle:
            handle.write("float MF_Required(float x) { return x; }\n")
        _, entries = emit.emit_export(self.export, RULEBOOK, self.library)
        files, _ = emit.write_drafts(self.export, self.drafts, entries, directory, install=True)
        notes = {item.relative: item.note for item in files}
        self.assertTrue(notes["Functions/MF_Uses.slang"].startswith("installed as"))
        self.assertFalse(notes["Functions/MF_Required.slang"].startswith("installed"))
        status = {item.path: item.status for item in library.library_status(self.export, RULEBOOK, self.library)}
        self.assertEqual(status, {USES: library.REUSE, REQUIRED: library.CONFLICT})

    def test_a_library_file_with_open_points_is_a_draft_and_blocks_the_scaffold(self):
        export_dir = self.export.directory
        for path, graph_text in ((USES, None), (REQUIRED, None)):
            entry = next(item for item in self.entries if item.path == path)
            os.makedirs(os.path.dirname(entry.file), exist_ok=True)
            with open(entry.file, "w", encoding="utf-8") as handle:
                handle.write(self.drafts[path].text + ("// TODO(mgx): check\n" if path == USES else ""))
        statuses = {item.path: item.status for item in library.library_status(self.export, RULEBOOK, self.library)}
        self.assertEqual(statuses, {USES: library.DRAFT, REQUIRED: library.REUSE})
        source_file = os.path.join(tempfile.mkdtemp(), "M.slang")
        with open(source_file, "w", encoding="utf-8") as handle:
            handle.write("void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo) { }")
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            code = mgx.main(["scaffold", export_dir, "--functions", self.library, "--source", source_file])
        self.assertEqual(code, 2)


class CommandTest(unittest.TestCase):
    @staticmethod
    def run_command(arguments):
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(io.StringIO()):
            code = mgx.main(arguments)
        return code, output.getvalue()

    def test_emit_writes_next_to_the_export_and_reports_open_points(self):
        export, directory = build([expression("MaterialFunctionCall_0", [], outputs=("UV",), properties={"MaterialFunction": USES}),
                                   expression("Add_1", [pin(0, "A", source=source("MaterialFunctionCall_0")), pin(1, "B", source=source("MaterialFunctionCall_0"))])],
                                  {"Roughness": source("Add_1")}, {USES: FunctionDraftTest.uses()})
        code, text = self.run_command(["emit", export.directory, "--functions", directory, "--install"])
        self.assertEqual(code, 0)
        self.assertIn("Material.slang:", text)
        self.assertIn("installed as Game/F/MF_Uses.slang", text)
        self.assertTrue(os.path.isfile(os.path.join(export.directory, "emitted", "Material.slang")))
        self.assertTrue(os.path.isfile(os.path.join(directory, "Game", "F", "MF_Uses.slang")))
        code, text = self.run_command(["emit", export.directory, "--functions", directory])
        self.assertIn("not drafted, the library already has it", text)


class PlanTest(unittest.TestCase):
    @staticmethod
    def lines(export, directory):
        return plan.build_plan(export, RULEBOOK, directory)

    def test_the_plan_summarizes_audit_functions_and_next_steps(self):
        export, directory = build([expression("MaterialFunctionCall_0", [], outputs=("UV",), properties={"MaterialFunction": USES}),
                                   expression("Add_1", [pin(0, "A", source=source("MaterialFunctionCall_0")), pin(1, "B", source=source("MaterialFunctionCall_0"))])],
                                  {"Roughness": source("Add_1")}, {USES: FunctionDraftTest.uses()})
        text = "\n".join(self.lines(export, directory))
        self.assertIn("audit: 0 error(s)", text)
        self.assertIn("settings: domain=surface blend=opaque shading=standard", text)
        self.assertIn("functions: 1 live  (1 missing)", text)
        self.assertIn("1 draft(s) without TODO(mgx)", text)
        self.assertIn("material draft: 0 TODO(mgx)", text)
        self.assertIn("next: 1. mgx emit --install", text)

    def test_audit_errors_come_first_and_open_points_are_tallied(self):
        export, directory = build([expression("FrobnicateSwitch_0"), expression("Frobnicate_1", [pin(0, "A", source=source("FrobnicateSwitch_0"))])],
                                  {"Roughness": source("Frobnicate_1")})
        text = "\n".join(self.lines(export, directory))
        self.assertIn("-> fix these first", text)
        self.assertIn("[error] unknown-node-live FrobnicateSwitch", text)
        self.assertIn("next: 1. fix the audit errors", text)
        self.assertIn("Frobnicate: no emit rule x1", text)

    def test_the_plan_command_prints_it(self):
        export, directory = build([expression("Constant_0", properties={"R": 1.0})], {"Roughness": source("Constant_0")})
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            code = mgx.main(["plan", export.directory, "--functions", directory])
        self.assertEqual(code, 0)
        self.assertIn("audit:", output.getvalue())


if __name__ == "__main__":
    unittest.main()
