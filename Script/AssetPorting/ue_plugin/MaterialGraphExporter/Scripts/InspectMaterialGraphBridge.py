"""UE Editor smoke/inspection script for MaterialGraphExporter.

Usage from the UE Python console:
    import sys
    sys.path.append(r"C:\Code\MaterialGraphExporter\Scripts")
    import InspectMaterialGraphBridge as test
    test.inspect("/Game/StarterContent/Materials/M_Tech_Hex_Tile")
"""

import json
import unreal


def _field(result, name):
    try:
        return result.get_editor_property(name)
    except Exception:
        return getattr(result, name)


def inspect(asset_path):
    asset = unreal.EditorAssetLibrary.load_asset(asset_path)
    if asset is None:
        raise RuntimeError("Asset was not found: {}".format(asset_path))

    bridge = unreal.MaterialGraphExporter
    unreal.log("[MaterialGraphExporter] bridge version: {}".format(bridge.get_bridge_version()))

    result = bridge.get_graph_semantics_json(asset)
    if not _field(result, "success"):
        raise RuntimeError(_field(result, "error"))

    document = json.loads(_field(result, "json"))
    comments = document.get("comments", [])
    unreal.log(
        "[MaterialGraphExporter] {} expressions, {} comments".format(
            len(document.get("expressions", {})), len(comments)
        )
    )
    for expression_path, expression in document.get("expressions", {}).items():
        for entry in expression.get("unserialized", []):
            unreal.log_warning(
                "[MaterialGraphExporter] unserialized {}.{}: {}".format(
                    expression_path, entry["property"], entry["reason"]
                )
            )
    for comment in comments:
        unreal.log(
            "[MaterialGraphExporter] comment={!r}, rect=({}, {}) {}x{}, nodes={}, source={}".format(
                comment.get("text", ""),
                comment.get("x"),
                comment.get("y"),
                comment.get("width"),
                comment.get("height"),
                len(comment.get("nodes", [])),
                comment.get("membershipSource", ""),
            )
        )

    if asset.get_class().get_name() == "Material":
        hlsl = bridge.get_material_hlsl_sections(asset)
        if _field(hlsl, "success"):
            unreal.log(
                "[MaterialGraphExporter] HLSL translator={}, platform={}, quality={}, pixel={} chars, vertex={} chars, uniforms={} chars".format(
                    _field(hlsl, "translator"),
                    _field(hlsl, "platform"),
                    _field(hlsl, "quality"),
                    len(_field(hlsl, "pixel")),
                    len(_field(hlsl, "vertex")),
                    len(_field(hlsl, "uniforms")),
                )
            )
        else:
            unreal.log_warning("[MaterialGraphExporter] HLSL unavailable: {}".format(_field(hlsl, "error")))

    return document


def main():
    """Inspect the first selected Material/Material Function when run as a script."""
    selected_assets = unreal.EditorUtilityLibrary.get_selected_assets()
    supported_classes = {"Material", "MaterialFunction", "MaterialFunctionInstance"}
    asset = next(
        (
            candidate
            for candidate in selected_assets
            if candidate is not None and candidate.get_class().get_name() in supported_classes
        ),
        None,
    )
    if asset is None:
        raise RuntimeError(
            "Select a Material or Material Function in the Content Browser, then execute this script again."
        )
    return inspect(asset.get_path_name())


if __name__ == "__main__":
    main()
