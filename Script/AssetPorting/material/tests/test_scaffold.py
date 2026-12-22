import contextlib
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import graph_ir
import instances
import params
import scaffold
import textures as textures_module
from rules import Rulebook
from test_pipeline import TEXTURE_INFO, bridge_graph, expression, pin, png_header, source, staged_file

CLASS_DEFAULTS = {
    "/Script/Engine.MaterialExpressionScalarParameter": {"ParameterName": "Param", "DefaultValue": 0, "Group": "None", "SortPriority": 32},
    "/Script/Engine.MaterialExpressionVectorParameter": {"ParameterName": "Param", "DefaultValue": [0, 0, 0, 0], "Group": "None", "SortPriority": 32},
    "/Script/Engine.MaterialExpressionStaticSwitchParameter": {"ParameterName": "Param", "DefaultValue": False, "Group": "None", "SortPriority": 32},
    "/Script/Engine.MaterialExpressionTextureSampleParameter2D": {"ParameterName": "None", "Group": "None", "SortPriority": 32, "SamplerSource": "SSM_FromTextureAsset"},
    "/Script/Engine.MaterialExpressionTextureSample": {"SamplerSource": "SSM_FromTextureAsset"},
}
TEXTURE_OUTPUTS = ("RGB", "R", "G", "B", "A", "RGBA")
BASE = "/Game/T/T_Base.T_Base"
MASK = "/Game/T/T_Mask.T_Mask"
SOURCE = """
void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)
{
    // GlowUnused is only mentioned in this comment
    float3 c = BaseMapTexture.Sample(BaseMapSampler, mi.texCoords[0]).rgb * TintValue;
    mo.baseColor = c * RoughAmount + MaskMapTexture.Sample(MaskMapSampler, mi.texCoords[0]).r + Glow.rgb;
    if (UseDetail) { }
}
"""


MATERIAL_DEFAULTS = {"MaterialDomain": "MD_Surface", "BlendMode": "BLEND_Opaque", "ShadingModel": "MSM_DefaultLit",
                     "TwoSided": False, "OpacityMaskClipValue": 0.3333, "bTangentSpaceNormal": True}


def material_bridge(**extra):
    extra.setdefault("materialDefaults", dict(MATERIAL_DEFAULTS))
    expressions = [
        expression("ScalarParameter_0", properties={"ParameterName": "Rough Amount", "DefaultValue": 0.5, "Group": "Surface", "SortPriority": 5}),
        expression("VectorParameter_1", outputs=TEXTURE_OUTPUTS, properties={"ParameterName": "Tint Value", "DefaultValue": [1, 0.5, 0.25, 1]}),
        expression("VectorParameter_2", outputs=TEXTURE_OUTPUTS, properties={"ParameterName": "Glow", "DefaultValue": [0, 1, 0, 1], "Group": "Surface"}),
        expression("StaticSwitchParameter_3", properties={"ParameterName": "Use Detail?", "Group": "Detail"}),
        expression("TextureSampleParameter2D_4", outputs=TEXTURE_OUTPUTS, properties={"ParameterName": "Base Map", "Texture": BASE, "Group": "Surface"}),
        expression("TextureSample_5", outputs=TEXTURE_OUTPUTS,
                   properties={"Texture": MASK, "SamplerSource": "SSM_Clamp_WorldGroupSettings"}),
        expression("Multiply_9", [pin(0, "A", source=source("VectorParameter_1", "RGB", 0, "rgb")),
                                  pin(1, "B", source=source("TextureSampleParameter2D_4", "RGB", 0, "rgb"))]),
        expression("Multiply_10", [pin(0, "A", source=source("VectorParameter_2", "RGBA", 5, "rgba")),
                                   pin(1, "B", source=source("ScalarParameter_0"))]),
        expression("Multiply_11", [pin(0, "A", source=source("StaticSwitchParameter_3")),
                                   pin(1, "B", source=source("TextureSample_5", "R", 1, "r"))]),
    ]
    return bridge_graph(expressions, outputs={"BaseColor": source("Multiply_9"), "EmissiveColor": source("Multiply_10"),
                                              "Roughness": source("Multiply_11")},
                        classDefaults=CLASS_DEFAULTS, **extra)


def make_export(bridge=None, textures=None, files=None):
    root = graph_ir.build_raw(bridge or material_bridge())
    info = textures if textures is not None else {
        BASE: dict(TEXTURE_INFO), MASK: dict(TEXTURE_INFO, compression="TC_GRAYSCALE", srgb=False)}
    directory = tempfile.mkdtemp()
    files = files or {path: staged_file(f"{os.path.basename(path)}.png") for path in info}
    graph_ir.write_export(directory, root, {}, {"owner": "/Game/M.M", "textures": info}, None, files)
    return graph_ir.load_export(directory)


def build(export=None, **options):
    options.setdefault("asset", "Project/Materials/M_Test")
    options.setdefault("texture_dir", "Project/Textures/Test")
    return scaffold.build_spec(export or make_export(), Rulebook.load_default(), **options)


class ParameterCollectionTest(unittest.TestCase):
    def test_names_types_groups_and_alpha_reads(self):
        found = params.collect_parameters(make_export(), Rulebook.load_default())
        by_name = {p.ue_name: p for p in found.parameters}
        self.assertEqual(found.errors, [])
        self.assertEqual(by_name["Rough Amount"].name, "RoughAmount")
        self.assertEqual(by_name["Use Detail?"].name, "UseDetail")
        self.assertEqual(by_name["Use Detail?"].kind, "bool")
        self.assertFalse(by_name["Tint Value"].reads_alpha)
        self.assertTrue(by_name["Glow"].reads_alpha)
        self.assertEqual(by_name["Rough Amount"].sort_priority, 5)
        self.assertEqual(by_name["Tint Value"].group, "")
        self.assertEqual(by_name["Base Map"].channels, "R+G+B")
        self.assertEqual([p.name for p in found.private_textures], ["T_Mask"])
        self.assertEqual(found.private_textures[0].sampler, {"address": "clamp"})

    def test_engine_content_texture_parameter_is_preserved_without_manifest(self):
        engine_texture = "/Engine/EngineMaterials/Noise.Noise"
        bridge = material_bridge()
        bridge["expressions"][graph_path("TextureSampleParameter2D_4")]["properties"]["Texture"] = engine_texture
        found = params.collect_parameters(make_export(bridge, textures={}), Rulebook.load_default())
        self.assertEqual(found.errors, [])
        parameter = next(p for p in found.parameters if p.ue_name == "Base Map")
        self.assertEqual(parameter.texture, engine_texture)
        self.assertNotIn(engine_texture, [p.texture for p in found.private_textures])

    def test_textures_without_mips_in_ue_are_imported_without_mips(self):
        info = {BASE: dict(TEXTURE_INFO, mipGenSettings="TMGS_FROM_TEXTURE_GROUP", lodGroup="TEXTUREGROUP_UI"),
                MASK: dict(TEXTURE_INFO, mipGenSettings="TMGS_FROM_TEXTURE_GROUP", lodGroup="TEXTUREGROUP_WORLD")}
        spec, _ = build(make_export(textures=info))
        by_asset = {item["asset"].rsplit("/", 1)[-1]: item for item in spec["textures"]}
        self.assertIs(by_asset["T_Base"].get("mips"), False)
        self.assertNotIn("mips", by_asset["T_Mask"])
        self.assertFalse(textures_module.generates_mips({"mipGenSettings": "TMGS_NO_MIPMAPS", "lodGroup": "TEXTUREGROUP_WORLD"}))
        self.assertTrue(textures_module.generates_mips({"mipGenSettings": "TMGS_FROM_TEXTURE_GROUP", "lodGroup": "TEXTUREGROUP_WORLD"}))
        self.assertTrue(textures_module.generates_mips({"mipGenSettings": "TMGS_LEAVE_EXISTING_MIPS", "lodGroup": "TEXTUREGROUP_UI"}))
        self.assertTrue(textures_module.generates_mips({}))

    def test_conflicting_redeclaration_and_name_collisions_are_errors(self):
        bridge = material_bridge()
        bridge["expressions"][graph_path("ScalarParameter_20")] = expression(
            "ScalarParameter_20", properties={"ParameterName": "Rough Amount", "DefaultValue": 0.9})
        bridge["expressions"][graph_path("Add_21")] = expression("Add_21", [pin(0, "A", source=source("ScalarParameter_20"))])
        bridge["materialOutputs"]["Metallic"] = source("Add_21")
        found = params.collect_parameters(make_export(bridge), Rulebook.load_default())
        self.assertEqual([name for name, _ in found.conflicts], ["RoughAmount"])
        self.assertTrue(all("declared again" in message for _, message in found.conflicts))

        bridge = material_bridge()
        bridge["expressions"][graph_path("ScalarParameter_0")]["properties"]["ParameterName"] = "Glow!"
        found = params.collect_parameters(make_export(bridge), Rulebook.load_default())
        self.assertTrue(any("both become the shader name 'Glow'" in error for error in found.errors))

    def test_sanitize_name(self):
        self.assertEqual(params.sanitize_name("Base Texture"), "BaseTexture")
        self.assertEqual(params.sanitize_name("1st Color"), "_1stColor")
        with self.assertRaises(ValueError):
            params.sanitize_name("???")

    def test_sanitize_parameter_name_upper_camel_case(self):
        self.assertEqual(params.sanitize_parameter_name("roughness"), "Roughness")
        self.assertEqual(params.sanitize_parameter_name("specular"), "Specular")
        self.assertEqual(params.sanitize_parameter_name("use_detail"), "UseDetail")
        self.assertEqual(params.sanitize_parameter_name("Base Texture"), "BaseTexture")
        self.assertEqual(params.sanitize_parameter_name("1st Color"), "_1stColor")


def graph_path(name):
    return f"/Game/M.M:MaterialExpression{name}"


class BuildSpecTest(unittest.TestCase):
    def test_groups_order_parameters_and_texture_assets(self):
        spec, report = build(private_names={"T_Mask": "MaskMap"})
        material = spec["materials"][0]
        self.assertEqual(material["groups"], ["Detail", "Surface"])
        self.assertEqual([p["name"] for p in material["parameters"]],
                         ["UseDetail", "RoughAmount", "BaseMap", "Glow", "TintValue"])
        by_name = {p["name"]: p for p in material["parameters"]}
        self.assertEqual(by_name["Glow"], {"name": "Glow", "type": "float4", "default": [0, 1, 0, 1], "group": "Surface"})
        self.assertEqual(by_name["TintValue"]["type"], "float3")
        self.assertEqual(by_name["BaseMap"]["texture"], "Project/Textures/Test/T_Base")
        self.assertEqual(material["privateTextures"],
                         [{"name": "MaskMap", "texture": "Project/Textures/Test/T_Mask", "sampler": {"address": "clamp"}}])
        self.assertEqual([t["asset"] for t in spec["textures"]], ["Project/Textures/Test/T_Base", "Project/Textures/Test/T_Mask"])
        self.assertTrue(all(os.path.isfile(t["source"]) for t in spec["textures"]))
        self.assertEqual(spec["textures"][1]["compression"], "grayscale")

    def test_source_filters_parameters_and_reports_what_it_dropped(self):
        spec, report = build(source_text=SOURCE, source_file="M.slang", private_names={"T_Mask": "MaskMap"})
        material = spec["materials"][0]
        self.assertEqual(material["sourceFile"], "M.slang")
        self.assertEqual({p["name"] for p in material["parameters"]}, {"UseDetail", "RoughAmount", "BaseMap", "Glow", "TintValue"})

        spec, report = build(source_text="void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo) { mo.metallic = RoughAmount; }")
        self.assertEqual([p["name"] for p in spec["materials"][0]["parameters"]], ["RoughAmount"])
        self.assertEqual(spec["textures"], [])
        text = "\n".join(report)
        self.assertIn("dropped (not referenced by the source): 'Base Map'", text)
        self.assertIn("dropped private texture", text)
        self.assertIn("--private-name T_Mask=<ShaderName>", text)

    def test_unknown_private_name_and_collisions_are_errors(self):
        with self.assertRaises(scaffold.ScaffoldError) as context:
            build(private_names={"T_Nope": "X"})
        self.assertIn("T_Nope", str(context.exception))
        with self.assertRaises(scaffold.ScaffoldError) as context:
            build(private_names={"T_Mask": "Glow"})
        self.assertIn("collides with a parameter", str(context.exception))

    def test_texture_without_exported_source_is_an_error(self):
        with self.assertRaises(scaffold.ScaffoldError) as context:
            build(make_export(textures={BASE: dict(TEXTURE_INFO)}))
        self.assertIn(MASK, str(context.exception))

    def test_material_settings_follow_ue_and_overrides_are_reported(self):
        bridge = material_bridge(materialProps={"BlendMode": "BLEND_Masked", "TwoSided": True, "DitherOpacityMask": True},
                                 materialDefaults={"MaterialDomain": "MD_Surface", "BlendMode": "BLEND_Opaque", "ShadingModel": "MSM_DefaultLit",
                                                   "TwoSided": False, "OpacityMaskClipValue": 0.3333, "DitherOpacityMask": False,
                                                   "bTangentSpaceNormal": True})
        spec, report = build(make_export(bridge))
        material = spec["materials"][0]
        self.assertEqual((material["domain"], material["blend"], material["shading"], material["doubleSided"]),
                         ("surface", "masked", "standard", True))
        self.assertEqual((material["alphaCutoff"], material["ditherOpacityMask"]), (0.3333, True))

        spec, report = build(make_export(bridge), overrides={"blend": "opaque"})
        material = spec["materials"][0]
        self.assertEqual(material["blend"], "opaque")
        self.assertNotIn("alphaCutoff", material)
        self.assertIn("blend was set by the command line", "\n".join(report))

    def test_unmapped_ue_settings_fail_instead_of_guessing(self):
        bridge = material_bridge(materialDefaults={"MaterialDomain": "MD_Surface", "BlendMode": "BLEND_Opaque", "ShadingModel": "MSM_Subsurface"})
        with self.assertRaises(scaffold.ScaffoldError) as context:
            build(make_export(bridge))
        self.assertIn("MSM_Subsurface", str(context.exception))
        spec, _ = build(make_export(bridge), overrides={"shading": "standard"})
        self.assertEqual(spec["materials"][0]["shading"], "standard")


def instance_document(owner="/Game/MI/MI_Red.MI_Red", **overrides):
    document = instances.build_instance_doc(
        owner, "/Game/M.M", [owner], {"scalar": {}, "vector": {}, "texture": {}, "staticSwitch": {}}, {}, [])
    document.update(overrides)
    return document


class InstanceTest(unittest.TestCase):
    def test_flatten_preserves_3d_texture_overrides(self):
        parameter = params.Parameter(ue_name="Cloud Noise", name="CloudNoise", kind="texture3d", texture="/Engine/T/Default.Default")
        overridden = "/Engine/T/Noise.Noise"
        overrides = instances.flatten_overrides([parameter], {"Cloud Noise": overridden})
        self.assertEqual(overrides["texture"], {"Cloud Noise": overridden})
        self.assertEqual(instances.texture_overrides([overrides]), [overridden])
        self.assertEqual(instances.flatten_overrides([parameter], {"Cloud Noise": parameter.texture})["texture"], {})
        with self.assertRaises(ValueError):
            instances.flatten_overrides([parameter], {"Cloud Noise": ""})
    def test_flatten_keeps_only_values_that_differ_from_the_defaults(self):
        found = params.collect_parameters(make_export(), Rulebook.load_default())
        effective = {"Rough Amount": 0.5, "Tint Value": [1, 0.5, 0.25, 1], "Glow": [0, 1, 0.5, 1], "Use Detail?": True, "Base Map": "/Game/T/T_Other.T_Other"}
        overrides = instances.flatten_overrides(found.parameters, effective)
        self.assertEqual(overrides, {"scalar": {}, "vector": {"Glow": [0.0, 1.0, 0.5, 1.0]}, "texture": {"Base Map": "/Game/T/T_Other.T_Other"},
                                     "staticSwitch": {"Use Detail?": True}})
        effective["Base Map"] = ""
        with self.assertRaises(ValueError):
            instances.flatten_overrides(found.parameters, effective)
        del effective["Glow"]
        with self.assertRaises(ValueError):
            instances.flatten_overrides(found.parameters, {k: v for k, v in effective.items() if k != "Base Map"})

    def test_base_overrides_prefer_the_instance_closest_to_the_leaf(self):
        merged = instances.merge_base_overrides([{"BlendMode": "BLEND_MASKED"}, {"BlendMode": "BLEND_OPAQUE", "TwoSided": True}])
        self.assertEqual(merged, {"BlendMode": "BLEND_MASKED", "TwoSided": True})

    def test_write_export_keeps_instances_written_earlier(self):
        root = graph_ir.build_raw(material_bridge())
        info = {BASE: dict(TEXTURE_INFO), MASK: dict(TEXTURE_INFO)}
        files = {BASE: staged_file("a.png"), MASK: staged_file("b.png")}
        directory = tempfile.mkdtemp()
        manifest = {"owner": "/Game/M.M", "textures": info}
        graph_ir.write_export(directory, root, {}, manifest, None, files, {"/Game/MI/MI_A.MI_A": instance_document("/Game/MI/MI_A.MI_A")})
        graph_ir.write_export(directory, root, {}, manifest, None, files, {"/Game/MI/MI_B.MI_B": instance_document("/Game/MI/MI_B.MI_B")})
        loaded = instances.load_instances(graph_ir.load_export(directory))
        self.assertEqual(sorted(loaded), ["/Game/MI/MI_A.MI_A", "/Game/MI/MI_B.MI_B"])
        with self.assertRaises(ValueError):
            graph_ir.write_export(directory, root, {}, manifest, None, files, {
                "/A/MI.MI": instance_document("/A/MI.MI"), "/B/MI.MI": instance_document("/B/MI.MI")})

    def test_scaffold_emits_one_template_and_an_instance_per_ue_instance(self):
        override_texture = "/Game/T/T_Alt.T_Alt"
        export = make_export(textures={BASE: dict(TEXTURE_INFO), MASK: dict(TEXTURE_INFO, compression="TC_GRAYSCALE"),
                                       override_texture: dict(TEXTURE_INFO)})
        red = instance_document("/Game/MI/MI_Red.MI_Red", scalar={"Rough Amount": 0.9}, vector={"Glow": [1, 0, 0, 1], "Tint Value": [0.1, 0.2, 0.3, 0.4]},
                                staticSwitch={"Use Detail?": True}, texture={"Base Map": override_texture, "Gone": BASE},
                                baseProperties={"BlendMode": "BLEND_MASKED", "OpacityMaskClipValue": 0.4, "TwoSided": True})
        plain = instance_document("/Game/MI/MI_Plain.MI_Plain")
        spec, report = build(export, instances={red["owner"]: red, plain["owner"]: plain}, source_text=SOURCE,
                             overrides={"blend": "masked"})
        self.assertEqual(len(spec["materials"]), 1)
        self.assertEqual([i["asset"] for i in spec["instances"]], ["Project/Materials/MI_Plain", "Project/Materials/MI_Red"])
        entry = spec["instances"][1]
        self.assertEqual(entry["parent"], "Project/Materials/M_Test")
        self.assertEqual([(p["name"], p["type"]) for p in entry["parameters"]],
                         [("UseDetail", "bool"), ("RoughAmount", "float"), ("BaseMap", "texture2d"), ("Glow", "float4"), ("TintValue", "float3")])
        self.assertEqual(entry["parameters"][4]["value"], [0.1, 0.2, 0.3])
        self.assertEqual(entry["parameters"][2]["texture"], "Project/Textures/Test/T_Alt")
        self.assertEqual(spec["materials"][0]["blend"], "masked")
        for instance in spec["instances"]:
            self.assertNotIn("blend", instance)
        self.assertEqual((entry["alphaCutoff"], entry["doubleSided"]), (0.4, True))
        self.assertIn("Project/Textures/Test/T_Alt", [t["asset"] for t in spec["textures"]])
        self.assertIn("ignored override of 'Gone'", "\n".join(report))

    def test_instance_blend_must_match_the_final_template(self):
        document = instance_document(baseProperties={"BlendMode": "BLEND_OPAQUE"})
        documents = {document["owner"]: document}
        spec, _ = build(instances=documents)
        self.assertNotIn("blend", spec["instances"][0])
        with self.assertRaisesRegex(scaffold.ScaffoldError, "MI_Red.*uses masked.*separate opaque material template"):
            build(instances=documents, overrides={"blend": "masked"})
        document["baseProperties"]["BlendMode"] = "BLEND_TRANSLUCENT"
        with self.assertRaisesRegex(scaffold.ScaffoldError, "MI_Red.*uses opaque.*separate translucent material template"):
            build(instances=documents)

    def test_scaffold_rejects_overrides_the_engine_cannot_express(self):
        document = instance_document(unsupportedBaseProperties=["ShadingModel"])
        with self.assertRaises(scaffold.ScaffoldError) as context:
            build(instances={document["owner"]: document})
        self.assertIn("ShadingModel", str(context.exception))
        other = instance_document(parent="/Game/Other.Other")
        with self.assertRaises(scaffold.ScaffoldError):
            build(instances={other["owner"]: other})


class TextureCompressionTest(unittest.TestCase):
    """BASE is the Base Map parameter, read through R+G+B; MASK is a private texture, read through R only."""

    @staticmethod
    def compressions(textures, files, **options):
        spec, report = build(make_export(textures=textures, files=files), **options)
        return {item["asset"].rsplit("/", 1)[-1]: item["compression"] for item in spec["textures"]}, "\n".join(report)

    def test_a_single_channel_texture_is_grayscale_only_where_the_material_reads_just_r(self):
        files = {BASE: staged_file("base.png", png_header(0)), MASK: staged_file("mask.png", png_header(0))}
        compressions, report = self.compressions({BASE: dict(TEXTURE_INFO), MASK: dict(TEXTURE_INFO)}, files)
        self.assertEqual(compressions, {"T_Base": "default", "T_Mask": "grayscale"})
        self.assertIn(f"{MASK}: compression grayscale instead of default (UE TC_DEFAULT)", report)
        self.assertNotIn(f"{BASE}:", report)

    def test_a_ue_grayscale_texture_that_is_read_through_rgb_becomes_default(self):
        files = {BASE: staged_file("base.png", png_header(0)), MASK: staged_file("mask.png", png_header(0))}
        textures = {BASE: dict(TEXTURE_INFO, compression="TC_GRAYSCALE"), MASK: dict(TEXTURE_INFO, compression="TC_GRAYSCALE")}
        compressions, report = self.compressions(textures, files)
        self.assertEqual(compressions, {"T_Base": "default", "T_Mask": "grayscale"})
        self.assertIn(f"{BASE}: compression default instead of grayscale", report)
        self.assertNotIn(f"{MASK}:", report)

    def test_an_override_texture_follows_how_the_overridden_parameter_is_read(self):
        override = "/Game/T/T_Alt.T_Alt"
        files = {BASE: staged_file("base.png", png_header(6)), MASK: staged_file("mask.png", png_header(0)),
                 override: staged_file("alt.png", png_header(0))}
        textures = {BASE: dict(TEXTURE_INFO), MASK: dict(TEXTURE_INFO), override: dict(TEXTURE_INFO, compression="TC_GRAYSCALE")}
        red = instance_document("/Game/MI/MI_Red.MI_Red", texture={"Base Map": override})
        compressions, _ = self.compressions(textures, files, instances={red["owner"]: red}, source_text=SOURCE)
        self.assertEqual(compressions["T_Alt"], "default")


class ScaffoldCommandTest(unittest.TestCase):
    @staticmethod
    def run_quiet(arguments):
        import mgx
        with contextlib.redirect_stdout(io.StringIO()):
            return mgx.main(arguments)

    def test_several_sources_are_joined_in_order_into_one_file_next_to_the_spec(self):
        import json
        export = make_export()
        work = tempfile.mkdtemp()
        helper = os.path.join(work, "Helper.slang")
        root = os.path.join(work, "M.slang")
        with open(helper, "w", encoding="utf-8") as handle:
            handle.write("float Helper(float x) { return x * RoughAmount; }")
        with open(root, "w", encoding="utf-8") as handle:
            handle.write("void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo) { mo.metallic = Helper(1.0) + Glow.r; }")
        out = os.path.join(work, "spec.json")

        code = self.run_quiet(["scaffold", export.directory, "--source", helper, "--source", root, "--out", out,
                         "--private-name", "T_Mask=MaskMap"])

        self.assertEqual(code, 0)
        with open(out, encoding="utf-8") as handle:
            spec = json.load(handle)
        self.assertEqual(spec["materials"][0]["sourceFile"], "spec.slang")
        with open(os.path.join(work, "spec.slang"), encoding="utf-8") as handle:
            combined = handle.read()
        self.assertLess(combined.index("Helper(float x)"), combined.index("evaluateMaterial"))
        self.assertEqual({p["name"] for p in spec["materials"][0]["parameters"]}, {"RoughAmount", "Glow"})

    def test_audit_errors_stop_the_scaffold_even_without_a_source(self):
        bridge = material_bridge()
        bridge["expressions"]["/Game/M.M:MaterialExpressionMultiply_11"]["class"] = "/Script/Engine.MaterialExpressionFrobnicateSwitch"
        export = make_export(bridge)
        errors = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(errors):
            import mgx
            code = mgx.main(["scaffold", export.directory])
        self.assertEqual(code, 2)
        self.assertIn("unknown-node-live", errors.getvalue())
        self.assertIn("FrobnicateSwitch", errors.getvalue())

    def test_a_single_source_is_referenced_in_place(self):
        import json
        export = make_export()
        work = tempfile.mkdtemp()
        root = os.path.join(work, "M.slang")
        with open(root, "w", encoding="utf-8") as handle:
            handle.write("void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo) { mo.metallic = Glow.r; }")
        out = os.path.join(work, "spec.json")
        self.assertEqual(self.run_quiet(["scaffold", export.directory, "--source", root, "--out", out]), 0)
        with open(out, encoding="utf-8") as handle:
            self.assertEqual(json.load(handle)["materials"][0]["sourceFile"], "M.slang")
        self.assertFalse(os.path.exists(os.path.join(work, "spec.slang")))


if __name__ == "__main__":
    unittest.main()
