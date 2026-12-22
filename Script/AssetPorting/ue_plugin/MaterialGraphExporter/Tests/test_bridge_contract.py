"""Run inside UE Editor's Python environment after enabling the plugin.

Set TEST_ASSET to a material with comments when using a different project.
"""

import json
import unreal


TEST_ASSET = "/Game/StarterContent/Materials/M_Tech_Hex_Tile"


def _field(result, name):
    try:
        return result.get_editor_property(name)
    except Exception:
        return getattr(result, name)


def run():
    assert str(unreal.MaterialGraphExporter.get_bridge_version()).startswith("1.")
    material = unreal.EditorAssetLibrary.load_asset(TEST_ASSET)
    assert material is not None, "Missing test material: {}".format(TEST_ASSET)

    first = unreal.MaterialGraphExporter.get_graph_semantics_json(material)
    second = unreal.MaterialGraphExporter.get_graph_semantics_json(material)
    assert _field(first, "success"), _field(first, "error")
    assert _field(second, "success"), _field(second, "error")
    assert _field(first, "json") == _field(second, "json"), "Graph JSON is not deterministic"

    graph = json.loads(_field(first, "json"))
    assert graph["version"] == 1
    assert graph["revision"] == 2
    assert graph["owner"]
    assert graph["expressions"]
    assert graph["classDefaults"]
    base_class_internals = {"Material", "Function", "MaterialExpressionGuid", "SubgraphExpression"}
    for expression_path, expression in graph["expressions"].items():
        assert expression_path
        assert expression["name"] == expression_path.rsplit(":", 1)[-1]
        assert expression["class"] in graph["classDefaults"]
        assert not base_class_internals & set(expression["properties"])
        assert isinstance(expression.get("comment", ""), str)
        for entry in expression.get("unserialized", []):
            assert entry["property"] and entry["reason"]
        for input_value in expression["inputs"]:
            source = input_value.get("source")
            if source:
                assert source["expression"] in graph["expressions"]
                assert isinstance(source["outputIndex"], int)

        if expression["class"].endswith("MaterialExpressionNamedRerouteUsage"):
            assert expression["properties"].get("Declaration") in graph["expressions"]
        if expression["class"].endswith("MaterialExpressionCustom"):
            lost = {entry["property"] for entry in expression.get("unserialized", [])}
            assert not lost & {"Inputs", "AdditionalOutputs", "AdditionalDefines"}

    if graph["ownerClass"].endswith(".Material"):
        assert isinstance(graph["materialProps"], dict)
        assert graph["materialDefaults"]

    for comment in graph["comments"]:
        assert comment["width"] > 0
        assert comment["height"] > 0
        assert isinstance(comment["nodes"], list)

    hlsl = unreal.MaterialGraphExporter.get_material_hlsl_sections(material)
    assert _field(hlsl, "success"), _field(hlsl, "error")
    assert _field(hlsl, "translator") in ("Legacy", "New")
    assert _field(hlsl, "platform")
    assert _field(hlsl, "pixel") or _field(hlsl, "vertex") or _field(hlsl, "uniforms")
    unreal.log("[MaterialGraphExporter] contract tests passed")


run()

