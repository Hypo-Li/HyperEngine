import copy
import io
import json
import os
import struct
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import audit as audit_module
import graph_ir
import mgx
import textures
from rules import Rulebook

OWNER = "/Game/M.M"


def path_of(name, owner=OWNER):
    return f"{owner}:MaterialExpression{name}"


def source(name, pin_name="", pin_index=0, swizzle="", owner=OWNER):
    value = {"expression": path_of(name, owner), "outputIndex": pin_index, "outputName": pin_name}
    if swizzle:
        value["swizzle"] = swizzle
    return value


def pin(index, name, **fields):
    return {"index": index, "name": name, "property": name, **fields}


def expression(name, inputs=(), outputs=("",), properties=None, **extra):
    class_name = name.rsplit("_", 1)[0]
    return {
        "class": f"/Script/Engine.MaterialExpression{class_name}",
        "name": f"MaterialExpression{name}",
        "x": 10, "y": 20,
        "inputs": list(inputs),
        "outputs": [{"index": index, "name": output} for index, output in enumerate(outputs)],
        "properties": properties or {},
        **extra,
    }


def bridge_graph(expressions, outputs=None, owner=OWNER, owner_class="/Script/Engine.Material", **extra):
    document = {
        "version": 1, "revision": 2, "owner": owner, "ownerClass": owner_class,
        "expressions": {path_of(item["name"][len("MaterialExpression"):], owner): item for item in expressions},
        "classDefaults": {}, "comments": [], "parameterGroups": [],
        "materialOutputs": outputs or {},
    }
    document.update(extra)
    return document


def simple_material():
    return bridge_graph(
        [
            expression("Constant_0", properties={"R": 0.5}),
            expression("TextureSample_1", [
                pin(0, "Coordinates", default={"property": "ConstCoordinate", "value": 0}),
                pin(1, "MipValue", required=False, requiresBuiltinDefault=True),
            ], outputs=("RGB", "R"), properties={"Texture": "/Game/T.T"}),
            expression("Multiply_2", [
                pin(0, "A", source=source("Constant_0")),
                pin(1, "B", source=source("TextureSample_1", "RGB", 0, swizzle="g")),
            ]),
            expression("Add_3", [pin(0, "A", default={"property": "ConstA", "value": 0.0})]),
        ],
        outputs={"BaseColor": source("Multiply_2")},
    )


def write_and_load(material, functions=None, manifest=None):
    directory = tempfile.mkdtemp()
    base_manifest = {"owner": OWNER, "valueTypes": {"available": True}, "hlsl": {"translator": "New"},
                     "textures": {"/Game/T.T": {"srgb": True, "compression": "TC_DEFAULT"}}}
    base_manifest.update(manifest or {})
    graph_ir.write_export(directory, material, functions or {}, base_manifest)
    return directory, graph_ir.load_export(directory)


class BuildRawTest(unittest.TestCase):
    def test_nodes_use_stable_ids_and_single_connection_form(self):
        raw = graph_ir.build_raw(simple_material())
        self.assertEqual(sorted(raw["nodes"]), ["Add_3", "Constant_0", "Multiply_2", "TextureSample_1"])
        self.assertEqual(raw["kind"], "material")
        multiply = raw["nodes"]["Multiply_2"]
        self.assertEqual(multiply["in"][0], {"pin": "A", "from": ["Constant_0", 0]})
        self.assertEqual(multiply["in"][1], {"pin": "B", "from": ["TextureSample_1", "RGB"], "swizzle": "g"})
        self.assertEqual(raw["outputs"]["BaseColor"], {"from": ["Multiply_2", 0]})

    def test_unconnected_pins_keep_default_or_implicit_marker(self):
        raw = graph_ir.build_raw(simple_material())
        coordinates, mip = raw["nodes"]["TextureSample_1"]["in"]
        self.assertEqual(coordinates["default"], {"property": "ConstCoordinate", "value": 0})
        self.assertEqual((mip.get("implicit"), mip.get("optional")), (True, True))
        self.assertNotIn("default", mip)

    def test_unnamed_and_duplicate_output_names_resolve_by_index(self):
        graph = bridge_graph(
            [
                expression("Constant3Vector_0", outputs=("None", "None", "None")),
                expression("Multiply_1", [pin(0, "A", source=source("Constant3Vector_0", "None", 2, swizzle="b"))]),
                expression("Foo_2", outputs=("X", "X", "Y")),
                expression("Multiply_3", [pin(0, "A", source=source("Foo_2", "X", 1)),
                                          pin(1, "B", source=source("Foo_2", "Y", 2))]),
            ],
            outputs={"BaseColor": source("Constant3Vector_0", "None", 1)},
        )
        raw = graph_ir.build_raw(graph)
        nodes = raw["nodes"]
        self.assertEqual(nodes["Constant3Vector_0"]["out"], ["", "", ""])
        self.assertEqual(nodes["Multiply_1"]["in"][0]["from"], ["Constant3Vector_0", 2])
        self.assertEqual(nodes["Multiply_3"]["in"][0]["from"], ["Foo_2", 1])
        self.assertEqual(nodes["Multiply_3"]["in"][1]["from"], ["Foo_2", "Y"])
        self.assertEqual(raw["outputs"]["BaseColor"]["from"], ["Constant3Vector_0", 1])
        _, export = write_and_load(raw)
        self.assertEqual(graph_ir.validate(export), [])

    def test_material_defaults_are_preserved(self):
        graph = simple_material()
        graph["materialDefaults"] = {"OpacityMaskClipValue": 0.3333}
        self.assertEqual(graph_ir.build_raw(graph)["materialDefaults"], {"OpacityMaskClipValue": 0.3333})

    def test_label_only_when_it_differs_from_the_property_name(self):
        graph = bridge_graph([expression("StaticSwitch_0", [dict(pin(0, "True"), property="A")])])
        entry = graph_ir.build_raw(graph)["nodes"]["StaticSwitch_0"]["in"][0]
        self.assertEqual((entry["pin"], entry["label"]), ("A", "True"))

    def test_expression_path_properties_become_refs(self):
        graph = bridge_graph([
            expression("NamedRerouteDeclaration_0", properties={"Name": "Mask"}),
            expression("NamedRerouteUsage_1", properties={"Declaration": path_of("NamedRerouteDeclaration_0")}),
        ])
        usage = graph_ir.build_raw(graph)["nodes"]["NamedRerouteUsage_1"]
        self.assertEqual(usage["props"]["Declaration"], {"ref": "NamedRerouteDeclaration_0"})

    def test_value_types_are_joined_and_conflicts_are_dropped(self):
        connection = {"outputExpression": path_of("Constant_0"), "outputIndex": 0,
                      "inputExpression": path_of("Multiply_2"), "inputIndex": 0, "valueType": "Float1"}
        raw = graph_ir.build_raw(simple_material(), {"connections": [connection]})
        self.assertEqual(raw["nodes"]["Multiply_2"]["in"][0]["vt"], "Float1")
        conflicting = {"connections": [connection, dict(connection, valueType="Float3")]}
        raw = graph_ir.build_raw(simple_material(), conflicting)
        self.assertNotIn("vt", raw["nodes"]["Multiply_2"]["in"][0])

    def test_comments_become_groups_and_empty_text_is_skipped(self):
        graph = simple_material()
        graph["comments"] = [
            {"text": "Base", "nodes": [path_of("Multiply_2"), path_of("Constant_0")], "membershipSource": "anchorContainment"},
            {"text": "  ", "nodes": []},
        ]
        groups = graph_ir.build_raw(graph)["groups"]
        self.assertEqual(groups, [{"comment": "Base", "nodes": ["Constant_0", "Multiply_2"], "source": "anchorContainment"}])

    def test_rejects_old_bridge_and_external_sources(self):
        old = simple_material()
        old["revision"] = 1
        with self.assertRaises(ValueError):
            graph_ir.build_raw(old)
        external = bridge_graph([expression("Multiply_0", [pin(0, "A", source=source("Missing_9"))])])
        with self.assertRaises(ValueError):
            graph_ir.build_raw(external)

    def test_function_graph_kind_and_plugin_class_names(self):
        graph = bridge_graph([expression("FunctionInput_0")], owner="/Game/F.F",
                             owner_class="/Script/Engine.MaterialFunction")
        self.assertEqual(graph_ir.build_raw(graph)["kind"], "function")
        self.assertEqual(graph_ir.node_type("/Script/Landscape.MaterialExpressionLandscapeLayerBlend"),
                         "Landscape.LandscapeLayerBlend")
        self.assertEqual(graph_ir.node_type("/Script/Engine.MaterialExpressionAdd"), "Add")


class ExportRoundTripTest(unittest.TestCase):
    def test_write_and_load_preserve_graphs_hlsl_and_function_closure(self):
        function = graph_ir.build_raw(bridge_graph(
            [expression("FunctionInput_0")], owner="/Game/F/MF_X.MF_X", owner_class="/Script/Engine.MaterialFunction"))
        material_bridge = simple_material()
        material_bridge["expressions"][path_of("Add_3")]["properties"]["MaterialFunction"] = "/Game/F/MF_X.MF_X"
        material = graph_ir.build_raw(material_bridge)
        directory = tempfile.mkdtemp()
        graph_ir.write_export(directory, material, {"/Game/F/MF_X.MF_X": function},
                              {"owner": OWNER}, {"translator": "New", "pixel": "float x;", "vertex": ""})
        export = graph_ir.load_export(directory)
        self.assertEqual(sorted(export.graphs), ["/Game/F/MF_X.MF_X", "Material"])
        self.assertEqual(export.manifest["hlsl"], {"translator": "New", "files": {"pixel": "pixel.hlsl"}})
        self.assertTrue(os.path.isfile(os.path.join(directory, "pixel.hlsl")))
        self.assertTrue(os.path.isfile(os.path.join(directory, "Functions", "MF_X.json")))
        self.assertFalse(os.path.exists(os.path.join(directory, "raw")))
        self.assertEqual((export.directory, export.data_directory), (os.path.abspath(directory),) * 2)

    def test_colliding_function_file_names_get_a_path_hash_suffix_on_the_later_path(self):
        material = graph_ir.build_raw(simple_material())
        directory = tempfile.mkdtemp()
        graph_ir.write_export(directory, material, {"/B/MF.MF": material, "/A/MF.MF": material, "/C/Other.Other": material}, {})
        files = graph_ir.load_export(directory).manifest["graphs"]["functions"]
        self.assertEqual(files["/A/MF.MF"], "Functions/MF.json")
        self.assertRegex(files["/B/MF.MF"], r"^Functions/MF_[0-9a-f]{6}\.json$")
        self.assertEqual(files["/C/Other.Other"], "Functions/Other.json")
        self.assertEqual(sorted(os.listdir(os.path.join(directory, "Functions"))),
                         sorted(name.split("/")[1] for name in files.values()))

    def test_stale_function_files_are_removed_on_rewrite_but_other_files_are_kept(self):
        material = graph_ir.build_raw(simple_material())
        directory = tempfile.mkdtemp()
        graph_ir.write_export(directory, material, {"/A/MF.MF": material}, {}, {"translator": "New", "pixel": "x"})
        for name in ("M.slang", "spec.json", "audit.json", os.path.join("Functions", "notes.txt")):
            with open(os.path.join(directory, name), "w", encoding="utf-8") as handle:
                handle.write("mine")
        graph_ir.write_export(directory, material, {}, {})
        self.assertFalse(os.path.exists(os.path.join(directory, "Functions", "MF.json")))
        self.assertFalse(os.path.exists(os.path.join(directory, "pixel.hlsl")))
        for name in ("M.slang", "spec.json", "audit.json", os.path.join("Functions", "notes.txt")):
            self.assertTrue(os.path.isfile(os.path.join(directory, name)), name)

    def test_an_export_in_the_earlier_raw_subdirectory_still_loads(self):
        material = graph_ir.build_raw(simple_material())
        directory = tempfile.mkdtemp()
        graph_ir.write_export(os.path.join(directory, "raw"), material, {}, {"owner": OWNER})
        for given in (directory, os.path.join(directory, "raw")):
            export = graph_ir.load_export(given)
            self.assertEqual(export.directory, os.path.abspath(directory))
            self.assertEqual(export.data_directory, os.path.abspath(os.path.join(directory, "raw")))
        with self.assertRaises(ValueError):
            graph_ir.load_export(tempfile.mkdtemp())


TEXTURE_INFO = {"srgb": True, "compression": "TC_DEFAULT", "noAlpha": False, "flipGreen": False,
                "addressX": "TA_WRAP", "addressY": "TA_WRAP", "filter": "TF_DEFAULT"}


def staged_file(name, content=b"png-bytes"):
    path = os.path.join(tempfile.mkdtemp(), name)
    with open(path, "wb") as handle:
        handle.write(content)
    return path


def png_header(color_type, width=4, height=4):
    """The signature and IHDR chunk of a PNG, enough for the channel count to be read."""
    return (b"\x89PNG\r\n\x1a\n" + struct.pack(">I", 13) + b"IHDR"
            + struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0) + b"\0\0\0\0")


class TextureExportTest(unittest.TestCase):
    def test_texture_files_are_copied_and_recorded_without_mutating_the_input(self):
        material = graph_ir.build_raw(simple_material())
        info = dict(TEXTURE_INFO)
        directory = tempfile.mkdtemp()
        graph_ir.write_export(directory, material, {}, {"owner": OWNER, "textures": {"/Game/T/T_Rock.T_Rock": info}},
                              None, {"/Game/T/T_Rock.T_Rock": staged_file("whatever.PNG")})
        manifest = graph_ir.load_export(directory).manifest
        self.assertEqual(manifest["textures"]["/Game/T/T_Rock.T_Rock"]["file"], "Textures/T_Rock.png")
        with open(os.path.join(directory, "Textures", "T_Rock.png"), "rb") as handle:
            self.assertEqual(handle.read(), b"png-bytes")
        self.assertNotIn("file", info)

    def test_textures_from_earlier_exports_are_kept_and_updated(self):
        material = graph_ir.build_raw(simple_material())
        directory = tempfile.mkdtemp()
        first = "/Game/T/T_First.T_First"
        second = "/Game/T/T_Second.T_Second"
        graph_ir.write_export(directory, material, {}, {"owner": OWNER, "textures": {first: dict(TEXTURE_INFO)}},
                              None, {first: staged_file("a.png", b"first-v1")})
        graph_ir.write_export(directory, material, {}, {"owner": OWNER, "textures": {second: dict(TEXTURE_INFO, srgb=False)}},
                              None, {second: staged_file("b.png", b"second")})
        textures_table = graph_ir.load_export(directory).manifest["textures"]
        self.assertEqual(sorted(textures_table), [first, second])
        self.assertEqual(textures_table[first]["file"], "Textures/T_First.png")
        self.assertFalse(textures_table[second]["srgb"])
        graph_ir.write_export(directory, material, {}, {"owner": OWNER, "textures": {first: dict(TEXTURE_INFO)}},
                              None, {first: staged_file("a.png", b"first-v2")})
        with open(os.path.join(directory, "Textures", "T_First.png"), "rb") as handle:
            self.assertEqual(handle.read(), b"first-v2")
        self.assertIn(second, graph_ir.load_export(directory).manifest["textures"])

    def test_unknown_texture_and_file_name_collisions_are_rejected(self):
        material = graph_ir.build_raw(simple_material())
        manifest = {"owner": OWNER, "textures": {"/A/T.T": TEXTURE_INFO, "/B/T.T": TEXTURE_INFO}}
        with self.assertRaises(ValueError):
            graph_ir.write_export(tempfile.mkdtemp(), material, {}, manifest, None, {"/C/Other.Other": staged_file("a.png")})
        with self.assertRaises(ValueError):
            graph_ir.write_export(tempfile.mkdtemp(), material, {}, manifest, None,
                                  {"/A/T.T": staged_file("a.png"), "/B/T.T": staged_file("b.png")})

    def test_import_settings_follow_the_ue_texture_settings(self):
        info = dict(TEXTURE_INFO, srgb=False, compression="TC_NORMALMAP", noAlpha=True, flipGreen=True,
                    addressX="TA_CLAMP", addressY="TA_MIRROR", filter="TF_NEAREST")
        self.assertEqual(textures.import_settings("/Game/T.T", info), {
            "srgb": False, "compression": "normal_map", "discardAlpha": True, "flipGreen": True,
            "sampler": {"filter": "point", "addressU": "clamp", "addressV": "mirror"}})

    def test_unmapped_ue_settings_are_errors(self):
        with self.assertRaises(ValueError):
            textures.import_settings("/Game/T.T", dict(TEXTURE_INFO, compression="TC_VECTORDISPLACEMENTMAP"))

    def test_png_channels_follow_the_color_type(self):
        counts = {color_type: textures.png_channels(staged_file("t.png", png_header(color_type)))
                  for color_type in (0, 2, 3, 4, 6)}
        self.assertEqual(counts, {0: 1, 2: 3, 3: 3, 4: 2, 6: 4})
        self.assertIsNone(textures.png_channels(staged_file("t.png", b"png-bytes")))
        self.assertIsNone(textures.png_channels(staged_file("t.png", png_header(0)[:20])))
        self.assertIsNone(textures.png_channels(os.path.join(tempfile.mkdtemp(), "missing.png")))

    @staticmethod
    def compression(ue_compression, source_file, reads_only_r):
        notes = []
        settings = textures.import_settings("/Game/T.T", dict(TEXTURE_INFO, compression=ue_compression), source_file, notes, reads_only_r)
        return settings["compression"], notes

    def test_a_single_channel_source_read_only_through_r_is_imported_as_grayscale(self):
        gray = staged_file("g.png", png_header(0))
        for ue_compression, mapped in (("TC_DEFAULT", "default"), ("TC_BC7", "high_quality"), ("TC_MASKS", "default")):
            compression, notes = self.compression(ue_compression, gray, True)
            self.assertEqual(compression, "grayscale", ue_compression)
            self.assertEqual(len(notes), 1)
            self.assertIn(f"instead of {mapped}", notes[0])

    def test_a_single_channel_source_read_through_more_than_r_keeps_the_ue_compression(self):
        gray = staged_file("g.png", png_header(0))
        self.assertEqual(self.compression("TC_DEFAULT", gray, False), ("default", []))
        self.assertEqual(self.compression("TC_BC7", gray, False), ("high_quality", []))

    def test_a_ue_grayscale_texture_falls_back_to_default_unless_only_r_is_read(self):
        for source_file in (staged_file("g.png", png_header(0)), staged_file("c.png", png_header(6))):
            self.assertEqual(self.compression("TC_GRAYSCALE", source_file, True), ("grayscale", []))
            compression, notes = self.compression("TC_GRAYSCALE", source_file, False)
            self.assertEqual(compression, "default")
            self.assertEqual(len(notes), 1)
            self.assertIn("reads more than R", notes[0])

    def test_other_sources_and_presets_are_left_alone(self):
        rgba = staged_file("t.png", png_header(6))
        self.assertEqual(self.compression("TC_DEFAULT", rgba, True), ("default", []))
        self.assertEqual(self.compression("TC_DEFAULT", staged_file("t.exr", b"exr"), True), ("default", []))
        self.assertEqual(self.compression("TC_HDR", staged_file("t.exr", b"exr"), False), ("hdr_uncompressed", []))
        self.assertEqual(self.compression("TC_HDR_COMPRESSED", staged_file("t.exr", b"exr"), False), ("hdr", []))
        self.assertEqual(self.compression("TC_NORMALMAP", staged_file("g.png", png_header(0)), True), ("normal_map", []))


class ValidateTest(unittest.TestCase):
    def codes(self, material, functions=None):
        _, export = write_and_load(graph_ir.build_raw(material), functions)
        return sorted(item.code for item in graph_ir.validate(export))

    def test_clean_graph_has_no_diagnostics(self):
        self.assertEqual(self.codes(simple_material()), [])

    def test_cycle(self):
        graph = bridge_graph([
            expression("Multiply_0", [pin(0, "A", source=source("Multiply_1"))]),
            expression("Multiply_1", [pin(0, "A", source=source("Multiply_0"))]),
        ])
        self.assertEqual(self.codes(graph), ["cycle"])

    def test_dangling_pin_and_duplicate_pin(self):
        raw = graph_ir.build_raw(simple_material())
        raw["nodes"]["Multiply_2"]["in"][0]["from"] = ["Constant_0", "Nope"]
        raw["nodes"]["Multiply_2"]["in"].append({"pin": "A"})
        _, export = write_and_load(raw)
        self.assertEqual(sorted(item.code for item in graph_ir.validate(export)), ["dangling-ref", "duplicate-pin"])

    def test_named_reroute_usage_needs_a_declaration(self):
        graph = bridge_graph([expression("NamedRerouteUsage_0")])
        self.assertEqual(self.codes(graph), ["declaration-missing"])

    def test_missing_function_and_function_cycle(self):
        graph = simple_material()
        graph["expressions"][path_of("Add_3")] = expression(
            "MaterialFunctionCall_3", properties={"MaterialFunction": "/Game/MF.MF"})
        self.assertEqual(self.codes(graph), ["missing-function"])

        def calling(owner, target):
            return graph_ir.build_raw(bridge_graph(
                [expression("MaterialFunctionCall_0", properties={"MaterialFunction": target})],
                owner=owner, owner_class="/Script/Engine.MaterialFunction"))
        functions = {"/Game/A.A": calling("/Game/A.A", "/Game/B.B"), "/Game/B.B": calling("/Game/B.B", "/Game/A.A")}
        self.assertIn("function-cycle", self.codes(simple_material(), functions))


class RulebookTest(unittest.TestCase):
    def test_default_rules_load_and_resolve_inheritance_and_wildcards(self):
        rulebook = Rulebook.load_default()
        self.assertEqual(rulebook.get("TextureSampleParameter2D")["kind"], "texture")
        self.assertIn("Coordinates", rulebook.get("TextureSampleParameter2D")["pins"])
        self.assertEqual(rulebook.get("SubstrateSlabBSDF")["kind"], "unsupported")
        self.assertIsNone(rulebook.get("Frobnicate"))

    def test_invalid_rules_are_all_reported(self):
        with self.assertRaises(ValueError) as context:
            Rulebook({"A": {"kind": "nope"}, "B": {"kind": "select"}, "C": {"kind": "expr", "pins": {"X": {"index": 1}}},
                      "D": {"extends": "Missing"}})
        message = str(context.exception)
        for fragment in ("A: unknown kind", "B: select rules need true and false", "C.X:", "D: extends unknown"):
            self.assertIn(fragment, message)


class AuditTest(unittest.TestCase):
    def audit(self, material_bridge, functions=None, rules=None):
        _, export = write_and_load(graph_ir.build_raw(material_bridge), functions)
        rulebook = Rulebook(rules) if rules is not None else Rulebook.load_default()
        report = audit_module.audit(export, rulebook)
        return report, {(item["code"], item.get("type", ""), item.get("detail", "")): item
                        for item in report["diagnostics"]}

    def test_live_and_dead_nodes_are_classified_separately(self):
        graph = simple_material()
        graph["expressions"][path_of("Add_3")]["class"] = "/Script/Engine.MaterialExpressionFrobnicateSwitch"
        graph["expressions"][path_of("Constant_0")]["class"] = "/Script/Engine.MaterialExpressionGizmoSwitch"
        report, found = self.audit(graph)
        self.assertEqual(found[("unknown-node-live", "GizmoSwitch", "")]["nodes"], ["Constant_0"])
        self.assertEqual(found[("unknown-node-live", "GizmoSwitch", "")]["severity"], "error")
        self.assertEqual(found[("unknown-node-dead", "FrobnicateSwitch", "")]["severity"], "warn")
        self.assertEqual(report["graphs"]["Material"], {"nodes": 4, "live": 3})
        self.assertFalse(report["valid"])

    def test_unruled_plain_nodes_are_generic_expressions_and_only_info(self):
        graph = simple_material()
        graph["expressions"][path_of("Multiply_2")]["class"] = "/Script/Engine.MaterialExpressionFrobnicate"
        report, found = self.audit(graph)
        self.assertEqual(found[("generic-node", "Frobnicate", "")]["severity"], "info")
        self.assertEqual(found[("generic-node", "Frobnicate", "")]["nodes"], ["Multiply_2"])
        self.assertTrue(report["valid"])
        self.assertEqual({entry["type"]: entry["kind"] for entry in report["types"]}["Frobnicate"], "generic")

    def test_a_generic_node_with_a_changed_property_or_an_implicit_pin_is_an_error(self):
        graph = simple_material()
        graph["expressions"][path_of("Multiply_2")]["class"] = "/Script/Engine.MaterialExpressionFrobnicate"
        graph["expressions"][path_of("Multiply_2")]["properties"]["Period"] = 3.0
        graph["expressions"][path_of("Multiply_2")]["inputs"].append(pin(2, "Time", requiresBuiltinDefault=True))
        report, found = self.audit(graph)
        self.assertEqual(found[("unruled-prop", "Frobnicate", "Period")]["severity"], "error")
        self.assertEqual(found[("unresolved-implicit-default", "Frobnicate", "Time")]["severity"], "error")
        self.assertFalse(report["valid"])

    def test_parameters_switches_and_plugin_nodes_without_a_rule_are_never_generic(self):
        rulebook = Rulebook.load_default()
        for node_type in ("FrobnicateParameter", "FrobnicateSwitch", "FrobnicateInterpolator", "FrobnicateMaterialAttributes",
                          "Landscape.Gizmo"):
            self.assertIsNone(rulebook.resolve(node_type), node_type)
        for node_type in ("Abs", "Max", "Floor", "CrossProduct", "VertexNormalWS", "Frobnicate"):
            self.assertIsNotNone(rulebook.resolve(node_type), node_type)

    def audit_node(self, class_name, properties, class_defaults=None):
        graph = simple_material()
        graph["expressions"][path_of("Multiply_2")]["class"] = f"/Script/Engine.MaterialExpression{class_name}"
        graph["expressions"][path_of("Multiply_2")]["properties"] = properties
        if class_defaults:
            graph["classDefaults"] = {f"/Script/Engine.MaterialExpression{class_name}": class_defaults}
        return self.audit(graph)

    def test_local_position_accepts_instance_and_component_origins_only(self):
        for properties in ({}, {"LocalOrigin": "Primitive", "IncludedOffsets": "ExcludeOffsets"}, {"IncludedOffsets": "ExcludeOffsets"}):
            report, found = self.audit_node("LocalPosition", properties, {"LocalOrigin": "Instance", "IncludedOffsets": "IncludeOffsets"})
            self.assertTrue(report["valid"], properties)
        report, found = self.audit_node("LocalPosition", {"LocalOrigin": "InstancePreSkinning"})
        self.assertEqual(found[("unsupported-value-live", "LocalPosition", "LocalOrigin = InstancePreSkinning")]["severity"], "error")
        self.assertFalse(report["valid"])

    def test_view_property_accepts_only_the_temporal_sample_index(self):
        defaults = {"Property": "MEVP_BufferSize"}
        report, _ = self.audit_node("ViewProperty", {"Property": "MEVP_TemporalSampleIndex"}, defaults)
        self.assertTrue(report["valid"])
        for properties in ({"Property": "MEVP_ViewSize"}, {}):
            report, found = self.audit_node("ViewProperty", properties, defaults)
            self.assertFalse(report["valid"], properties)
            self.assertTrue(any(code == "unsupported-value-live" for code, _, _ in found), properties)

    def test_supported_values_must_be_lists(self):
        with self.assertRaises(ValueError):
            Rulebook({"A": {"kind": "builtin", "supportedValues": {"P": "x"}}})

    def test_screen_position_is_a_builtin_and_passes_the_audit(self):
        graph = simple_material()
        graph["expressions"][path_of("Multiply_2")]["class"] = "/Script/Engine.MaterialExpressionScreenPosition"
        report, found = self.audit(graph)
        self.assertEqual(Rulebook.load_default().get("ScreenPosition")["kind"], "builtin")
        self.assertNotIn(("unsupported-live", "ScreenPosition", ""), found)
        self.assertTrue(report["valid"])

    def test_implicit_default_needs_a_pin_rule(self):
        _, found = self.audit(simple_material(), rules={"Constant": {"kind": "literal"}, "Multiply": {"kind": "expr"},
                                                         "TextureSample": {"kind": "texture"}, "Add": {"kind": "expr"}})
        self.assertIn(("unresolved-implicit-default", "TextureSample", "MipValue"), found)
        _, found = self.audit(simple_material())
        self.assertNotIn(("unresolved-implicit-default", "TextureSample", "MipValue"), found)

    def test_unserialized_unsupported_and_unconsumed_findings_only_for_live_nodes(self):
        graph = simple_material()
        graph["expressions"][path_of("Constant_0")]["unserialized"] = [{"property": "Blob", "reason": "bad"}]
        graph["expressions"][path_of("Constant_0")]["properties"]["Extra"] = 1
        graph["expressions"][path_of("Add_3")]["unserialized"] = [{"property": "DeadBlob", "reason": "bad"}]
        graph["expressions"][path_of("TextureSample_1")]["class"] = "/Script/Engine.MaterialExpressionSubstrateSlabBSDF"
        _, found = self.audit(graph)
        self.assertIn(("unserialized-live", "Constant", "Blob"), found)
        self.assertNotIn(("unserialized-live", "Add", "DeadBlob"), found)
        self.assertIn(("unconsumed-prop", "Constant", "Extra"), found)
        self.assertNotIn(("unconsumed-prop", "Constant", "R"), found)
        self.assertIn(("unsupported-live", "SubstrateSlabBSDF", ""), found)

    def test_default_properties_count_as_consumed(self):
        graph = bridge_graph([expression("Multiply_0", [pin(0, "A", default={"property": "ConstA", "value": 2})],
                                         properties={"ConstA": 2})],
                             outputs={"BaseColor": source("Multiply_0")})
        _, found = self.audit(graph, rules={"Multiply": {"kind": "expr", "consumes": []}})
        self.assertNotIn(("unconsumed-prop", "Multiply", "ConstA"), found)

    def test_output_nodes_are_roots_and_unknown_output_suffix_is_conservatively_live(self):
        graph = bridge_graph([expression("FunctionOutput_0"), expression("MysteryOutput_1")],
                             owner="/Game/F.F", owner_class="/Script/Engine.MaterialFunction")
        function = graph_ir.build_raw(graph)
        rulebook = Rulebook.load_default()
        self.assertEqual(audit_module.live_nodes(function, rulebook), {"FunctionOutput_0", "MysteryOutput_1"})

    def test_nodes_without_outputs_are_roots_so_unsupported_sinks_are_reported(self):
        graph = simple_material()
        graph["expressions"][path_of("SubstrateSlabBSDF_9")] = expression("SubstrateSlabBSDF_9", outputs=())
        report, found = self.audit(graph)
        self.assertIn(("unsupported-live", "SubstrateSlabBSDF", ""), found)
        self.assertEqual(report["graphs"]["Material"]["live"], 4)

    def test_first_person_nodes_are_accepted_by_the_rules(self):
        graph = simple_material()
        graph["expressions"][path_of("FirstPersonOutput_9")] = expression("FirstPersonOutput_9", outputs=())
        graph["expressions"][path_of("IsFirstPerson_8")] = expression("IsFirstPerson_8")
        report, found = self.audit(graph)
        self.assertFalse([item for item in report["diagnostics"] if item["severity"] == "error"])

    def test_texture_and_export_level_warnings(self):
        directory = tempfile.mkdtemp()
        graph_ir.write_export(directory, graph_ir.build_raw(simple_material()), {},
                              {"owner": OWNER, "valueTypes": {"available": False, "error": "legacy"},
                               "hlsl": {"error": "no resource"}, "textures": {}})
        report = audit_module.audit(graph_ir.load_export(directory), Rulebook.load_default())
        codes = {item["code"] for item in report["diagnostics"]}
        self.assertTrue({"texture-meta-missing", "valuetype-missing", "hlsl-missing"} <= codes)

    def test_function_findings_are_attributed_to_their_graph(self):
        function = graph_ir.build_raw(bridge_graph(
            [expression("GizmoSwitch_0", outputs=("",)), expression("FunctionOutput_1", [pin(0, "Input", source=source("GizmoSwitch_0", owner="/Game/F/MF.MF"))])],
            owner="/Game/F/MF.MF", owner_class="/Script/Engine.MaterialFunction"))
        material = simple_material()
        material["expressions"][path_of("Add_3")]["properties"]["MaterialFunction"] = "/Game/F/MF.MF"
        material["expressions"][path_of("Add_3")]["class"] = "/Script/Engine.MaterialExpressionMaterialFunctionCall"
        report, found = self.audit(material, {"/Game/F/MF.MF": function})
        self.assertEqual(found[("unknown-node-live", "GizmoSwitch", "")]["graph"], "/Game/F/MF.MF")


class LintAndCliTest(unittest.TestCase):
    def test_lint_reports_unruled_types_and_stale_pin_rules(self):
        _, export = write_and_load(graph_ir.build_raw(simple_material()))
        rulebook = Rulebook({"Multiply": {"kind": "expr", "pins": {"Ghost": {"ignored": True}}},
                             "Constant": {"kind": "literal", "consumes": ["Missing"]}, "Spare": {"kind": "expr"}})
        report = audit_module.lint_rules([export], rulebook)
        self.assertEqual(report["unruled"], ["Add", "TextureSample"])
        self.assertEqual(report["unseenPins"], ["Multiply.Ghost"])
        self.assertTrue(any("Missing" in problem for problem in report["problems"]))
        self.assertEqual(report["unseen"], ["Spare"])

    def test_cli_audit_writes_report_and_sets_exit_code(self):
        broken = simple_material()
        broken["expressions"][path_of("Constant_0")]["class"] = "/Script/Engine.MaterialExpressionGizmoSwitch"
        directory, _ = write_and_load(graph_ir.build_raw(broken))
        with redirect_stdout(io.StringIO()):
            self.assertEqual(mgx.main(["audit", directory]), 1)
            self.assertEqual(mgx.main(["audit", directory, "--allow-errors"]), 0)
        with open(os.path.join(directory, "audit.json"), encoding="utf-8") as handle:
            self.assertFalse(json.load(handle)["valid"])

    def test_cli_audit_passes_on_a_covered_graph(self):
        graph = copy.deepcopy(simple_material())
        del graph["expressions"][path_of("Add_3")]
        directory, _ = write_and_load(graph_ir.build_raw(graph))
        with redirect_stdout(io.StringIO()):
            self.assertEqual(mgx.main(["audit", directory]), 0)


if __name__ == "__main__":
    unittest.main()
