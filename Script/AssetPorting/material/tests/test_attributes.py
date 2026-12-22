import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import attributes
import audit as audit_module
import graph_ir
import params
import scaffold
import trace
from rules import Rulebook, chosen_pin
from test_pipeline import bridge_graph, expression, pin, source
from test_scaffold import MATERIAL_DEFAULTS

FUNCTION = "/Game/F/MF_Bounce.MF_Bounce"
RULEBOOK = Rulebook.load_default()
ATTRIBUTE_OUTPUTS = ("",)


def make_pins(connected):
    names = ["BaseColor", "Metallic", "Specular", "Roughness", "Anisotropy", "EmissiveColor", "Opacity", "OpacityMask",
             "Normal", "Tangent", "WorldPositionOffset", "SubsurfaceColor", "ClearCoat", "ClearCoatRoughness",
             "AmbientOcclusion", "Refraction", "PixelDepthOffset", "ShadingModel", "Displacement"]
    return [pin(index, name, **({"source": connected[name]} if name in connected else {})) for index, name in enumerate(names)]


def function_bridge():
    """MF_Bounce: the Normal branch returns the input bundle, the RayTraced branch rebuilds it with a world position offset."""
    return bridge_graph(
        [
            expression("FunctionInput_0", properties={"InputName": "In", "InputType": "FunctionInput_MaterialAttributes"}),
            expression("MakeMaterialAttributes_1", make_pins({"WorldPositionOffset": source("FunctionInput_0", owner=FUNCTION)}),
                       outputs=ATTRIBUTE_OUTPUTS),
            expression("RayTracingQualitySwitch_2", [pin(0, "Normal", source=source("FunctionInput_0", owner=FUNCTION)),
                                                      pin(1, "RayTraced", source=source("MakeMaterialAttributes_1", owner=FUNCTION))]),
            expression("FunctionOutput_3", [pin(0, "A", source=source("RayTracingQualitySwitch_2", owner=FUNCTION))], outputs=(),
                       properties={"OutputName": "Result"}),
        ],
        owner=FUNCTION, owner_class="/Script/Engine.MaterialFunction")


def material_bridge(connected=("BaseColor", "Roughness"), wire_function=True, **extra):
    sources = {name: source("Constant_0") for name in connected}
    bundle = source("MakeMaterialAttributes_2")
    expressions = [
        expression("Constant_0", properties={"R": 0.5}),
        expression("Constant_9", properties={"R": 1.0}),
        expression("MakeMaterialAttributes_2", make_pins(sources), outputs=ATTRIBUTE_OUTPUTS),
    ]
    if wire_function:
        expressions.append(expression("MaterialFunctionCall_3", [pin(0, "In (MA)", source=source("MakeMaterialAttributes_2"))],
                                      outputs=("Result",), properties={"MaterialFunction": FUNCTION}))
        bundle = source("MaterialFunctionCall_3", "Result")
    return bridge_graph(expressions, outputs={"MaterialAttributes": bundle, "Metallic": source("Constant_9")},
                        materialProps={"bUseMaterialAttributes": True}, materialDefaults=dict(MATERIAL_DEFAULTS), **extra)


def load(material, functions=None):
    directory = tempfile.mkdtemp()
    graph_ir.write_export(directory, graph_ir.build_raw(material),
                          {path: graph_ir.build_raw(bridge) for path, bridge in (functions or {}).items()}, {"owner": "/Game/M.M"})
    return graph_ir.load_export(directory)


def default_export(**options):
    return load(material_bridge(**options), {FUNCTION: function_bridge()})


class ChooseRuleTest(unittest.TestCase):
    def test_the_first_connected_preferred_pin_wins_and_the_last_is_the_fallback(self):
        rule = RULEBOOK.get("QualitySwitch")
        node = {"in": [{"pin": "Default", "from": ["A", 0]}, {"pin": "High"}]}
        self.assertEqual(chosen_pin(node, rule), "Default")
        node["in"][1]["from"] = ["B", 0]
        self.assertEqual(chosen_pin(node, rule), "High")
        self.assertEqual(chosen_pin({"in": []}, RULEBOOK.get("FeatureLevelSwitch")), "Default")
        self.assertEqual(chosen_pin({"in": [{"pin": "SM5", "from": ["A", 0]}]}, RULEBOOK.get("FeatureLevelSwitch")), "SM5")
        self.assertEqual(chosen_pin({"in": []}, RULEBOOK.get("RayTracingQualitySwitch")), "Normal")

    def test_choose_rules_need_a_prefer_list(self):
        with self.assertRaises(ValueError):
            Rulebook({"Pick": {"kind": "choose"}})

    def test_shading_path_switch_uses_deferred_label_then_default(self):
        rule = RULEBOOK.get("ShadingPathSwitch")
        node = {"in": [{"pin": "Default", "from": ["A", 0]},
                       {"pin": "Inputs", "label": "Deferred", "from": ["B", 0]},
                       {"pin": "Mobile", "from": ["C", 0]}]}
        self.assertEqual(chosen_pin(node, rule), "Inputs")
        del node["in"][1]["from"]
        self.assertEqual(chosen_pin(node, rule), "Default")

    def test_only_the_chosen_branch_is_live(self):
        export = default_export()
        function = export.graphs[FUNCTION].data
        live = audit_module.live_nodes(function, RULEBOOK)
        self.assertIn("FunctionInput_0", live)
        self.assertNotIn("MakeMaterialAttributes_1", live)

    def test_trace_shows_only_the_chosen_input(self):
        export = default_export()
        text = "\n".join(trace.Tracer(export, RULEBOOK, FUNCTION).trace("Result"))
        self.assertIn("choose: Normal", text)
        self.assertNotIn("RayTraced <-", text)


class ActiveOutputTest(unittest.TestCase):
    def test_leftover_pin_connections_are_ignored_when_material_attributes_are_used(self):
        export = default_export()
        root = export.graphs["Material"].data
        self.assertEqual(sorted(graph_ir.active_outputs(root)), ["MaterialAttributes"])
        self.assertNotIn("Constant_9", audit_module.live_nodes(root, RULEBOOK))
        self.assertEqual(trace.Tracer(export, RULEBOOK, "Material").targets(), ["MaterialAttributes"])

    def test_all_outputs_count_without_material_attributes(self):
        bridge = material_bridge()
        del bridge["materialProps"]
        root = graph_ir.build_raw(bridge)
        self.assertEqual(sorted(graph_ir.active_outputs(root)), ["MaterialAttributes", "Metallic"])


class AttributeAuditTest(unittest.TestCase):
    @staticmethod
    def found(export):
        report = audit_module.audit(export, RULEBOOK)
        return report, {(item["code"], item.get("type", ""), item.get("detail", "")): item for item in report["diagnostics"]}

    def test_a_supported_bundle_passes_the_audit(self):
        report, _ = self.found(default_export())
        self.assertEqual([item for item in report["diagnostics"] if item["severity"] == "error"], [])

    def test_an_attribute_without_a_material_output_field_is_an_error(self):
        report, found = self.found(load(material_bridge(connected=("BaseColor", "WorldPositionOffset"), wire_function=False)))
        self.assertEqual(found[("unsupported-attribute-live", "MakeMaterialAttributes", "WorldPositionOffset")]["severity"], "error")
        self.assertFalse(report["valid"])

    def test_reading_an_unsupported_attribute_from_a_break_node_is_an_error(self):
        bridge = bridge_graph(
            [
                expression("Constant_0", properties={"R": 1.0}),
                expression("MakeMaterialAttributes_1", make_pins({"BaseColor": source("Constant_0")}), outputs=ATTRIBUTE_OUTPUTS),
                expression("BreakMaterialAttributes_2", [pin(0, "MaterialAttributes", source=source("MakeMaterialAttributes_1"))],
                           outputs=("BaseColor", "WorldPositionOffset")),
                expression("Add_3", [pin(0, "A", source=source("BreakMaterialAttributes_2", "BaseColor", 0)),
                                     pin(1, "B", source=source("BreakMaterialAttributes_2", "WorldPositionOffset", 1))]),
            ],
            outputs={"BaseColor": source("Add_3")}, materialDefaults=dict(MATERIAL_DEFAULTS))
        report, found = self.found(load(bridge))
        item = found[("unsupported-attribute-live", "BreakMaterialAttributes", "WorldPositionOffset")]
        self.assertEqual(item["nodes"], ["Add_3"])
        self.assertNotIn(("unsupported-attribute-live", "BreakMaterialAttributes", "BaseColor"), found)


class ConnectedAttributesTest(unittest.TestCase):
    def test_the_bundle_is_followed_through_a_call_and_the_constant_switch(self):
        self.assertEqual(attributes.connected_attributes(default_export(), RULEBOOK), {"BaseColor", "Roughness"})

    def test_a_material_without_material_attributes_resolves_to_none(self):
        bridge = material_bridge()
        del bridge["materialProps"]
        bridge["materialOutputs"] = {"BaseColor": source("Constant_0")}
        self.assertIsNone(attributes.connected_attributes(load(bridge, {FUNCTION: function_bridge()}), RULEBOOK))

    def test_an_unknown_producer_is_reported(self):
        bridge = material_bridge(wire_function=False)
        bridge["expressions"]["/Game/M.M:MaterialExpressionMakeMaterialAttributes_2"]["class"] = "/Script/Engine.MaterialExpressionFrobnicate"
        with self.assertRaises(attributes.AttributeResolutionError):
            attributes.connected_attributes(load(bridge), RULEBOOK)

    def test_scaffold_takes_anisotropy_and_the_shading_model_from_the_bundle(self):
        def settings(connected):
            _, report = scaffold.build_spec(default_export(connected=connected), RULEBOOK, asset="Project/Materials/M",
                                            texture_dir="Project/Textures/M")
            spec, _ = scaffold.build_spec(default_export(connected=connected), RULEBOOK, asset="Project/Materials/M",
                                          texture_dir="Project/Textures/M")
            return spec["materials"][0], report

        plain, report = settings(("BaseColor",))
        self.assertNotIn("anisotropic", plain)
        self.assertEqual(plain["shading"], "standard")
        self.assertIn("connected attributes: BaseColor", "\n".join(report))

        anisotropic, _ = settings(("BaseColor", "Anisotropy"))
        self.assertTrue(anisotropic["anisotropic"])
        self.assertEqual(settings(("BaseColor", "ShadingModel"))[0]["shading"], "from_material")


class ParameterRuleTest(unittest.TestCase):
    def test_engine_volume_texture_parameter_survives_before_and_after_manifest(self):
        texture = "/Engine/EngineResources/DefaultVolumeTexture.DefaultVolumeTexture"
        bridge = bridge_graph(
            [expression("TextureObjectParameter_0", outputs=("",), properties={
                "ParameterName": "Noise_Texture3D", "Texture": texture})],
            outputs={"BaseColor": source("TextureObjectParameter_0")}, materialDefaults=dict(MATERIAL_DEFAULTS))
        export = load(bridge)
        before = params.collect_parameters(export, RULEBOOK)
        self.assertEqual([(p.ue_name, p.kind, p.texture) for p in before.parameters],
                         [("Noise_Texture3D", "texture2d", texture)])
        export.manifest["textures"] = {texture: {"dimension": "3d"}}
        after = params.collect_parameters(export, RULEBOOK)
        self.assertEqual([(p.ue_name, p.kind, p.texture) for p in after.parameters],
                         [("Noise_Texture3D", "texture3d", texture)])

    def test_a_texture_object_parameter_is_a_texture_parameter(self):
        bridge = bridge_graph(
            [expression("TextureObjectParameter_0", outputs=("",), properties={
                "ParameterName": "Height Map", "Group": "Height", "Texture": "/Game/T/T_White.T_White"})],
            outputs={"BaseColor": source("TextureObjectParameter_0")}, materialDefaults=dict(MATERIAL_DEFAULTS))
        found = params.collect_parameters(load(bridge), RULEBOOK)
        self.assertEqual([(p.ue_name, p.kind, p.texture) for p in found.parameters],
                         [("Height Map", "texture2d", "/Game/T/T_White.T_White")])
        self.assertEqual(found.errors, [])

    def test_a_vertex_interpolator_is_an_alias(self):
        self.assertEqual(RULEBOOK.get("VertexInterpolator")["kind"], "alias")


if __name__ == "__main__":
    unittest.main()
