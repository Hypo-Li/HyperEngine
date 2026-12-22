"""Collect a Material, its function closure and optionally its Material Instances into a raw export directory. Run inside Unreal Editor."""

from __future__ import annotations

import importlib
import json
import os
import shutil
import sys
import tempfile
from typing import Any, Dict, Iterable, List, Optional, Tuple

import unreal

try:
    _SCRIPT_DIRECTORY = os.path.dirname(os.path.abspath(__file__))
    _MATERIAL_DIRECTORY = os.path.join(os.path.dirname(_SCRIPT_DIRECTORY), "material")
    if _MATERIAL_DIRECTORY not in sys.path:
        sys.path.insert(0, _MATERIAL_DIRECTORY)
except NameError:
    pass

def _fresh(name: str) -> Any:
    return importlib.reload(importlib.import_module(name))


# Dependencies first: a module that does `from x import y` must be loaded after x was reloaded.
graph_ir = _fresh("graph_ir")
rules = _fresh("rules")
audit = _fresh("audit")
params = _fresh("params")
instances = _fresh("instances")

_HLSL_FIELDS = ("translator", "platform", "quality", "pixel", "vertex", "uniforms")
# C++ name -> (override flag, value) Python property names of FMaterialInstanceBasePropertyOverrides.
_SUPPORTED_BASE_OVERRIDES = {
    "BlendMode": ("override_blend_mode", "blend_mode"),
    "OpacityMaskClipValue": ("override_opacity_mask_clip_value", "opacity_mask_clip_value"),
    "TwoSided": ("override_two_sided", "two_sided"),
}


def _field(result: Any, name: str, default: Any = None) -> Any:
    if isinstance(result, dict):
        return result.get(name, default)
    try:
        return result.get_editor_property(name)
    except Exception:
        return getattr(result, name, default)


def _bridge() -> Any:
    bridge = getattr(unreal, "MaterialGraphExporter", None)
    if bridge is None:
        raise RuntimeError("The MaterialGraphExporter plugin is not loaded.")
    return bridge


def _graph_semantics(owner: Any) -> Dict[str, Any]:
    result = _bridge().get_graph_semantics_json(owner)
    if not bool(_field(result, "success")):
        raise RuntimeError(f"MaterialGraphExporter bridge failed: {_field(result, 'error', 'unknown error')}")
    return json.loads(str(_field(result, "json", "")))


def _value_types(material: Any) -> Tuple[Optional[Dict[str, Any]], Dict[str, Any]]:
    result = _bridge().get_material_connection_types_json(material)
    if bool(_field(result, "success")):
        return json.loads(str(_field(result, "json", ""))), {"available": True}
    return None, {"available": False, "error": str(_field(result, "error", "unknown error"))}


def _hlsl(material: Any) -> Dict[str, Any]:
    result = _bridge().get_material_hlsl_sections(material)
    if not bool(_field(result, "success")):
        return {"error": str(_field(result, "error", "unknown error"))}
    values = {name: _field(result, name) for name in _HLSL_FIELDS}
    return {name: value for name, value in values.items() if value not in (None, "")}


def _enum_name(value: Any) -> str:
    return str(getattr(value, "name", value))


def _texture_info(texture: Any) -> Dict[str, Any]:
    is_volume = texture.get_class().get_name() == "VolumeTexture"
    info = {
        "dimension": "3d" if is_volume else "2d",
        "srgb": bool(texture.get_editor_property("srgb")),
        "compression": _enum_name(texture.get_editor_property("compression_settings")),
        "noAlpha": bool(texture.get_editor_property("compression_no_alpha")),
        "flipGreen": bool(texture.get_editor_property("flip_green_channel")),
        "filter": _enum_name(texture.get_editor_property("filter")),
        "mipGenSettings": _enum_name(texture.get_editor_property("mip_gen_settings")),
        "lodGroup": _enum_name(texture.get_editor_property("lod_group")),
    }
    if is_volume:
        address = _enum_name(texture.get_editor_property("address_mode"))
        info.update(addressX=address, addressY=address, addressZ=address)
    else:
        info.update(addressX=_enum_name(texture.get_editor_property("address_x")),
                    addressY=_enum_name(texture.get_editor_property("address_y")))
    return info


def _export_texture_source(path: str, texture: Any, staging_directory: str) -> str:
    """Export source pixels; volume textures use DDS, 2D textures use PNG or EXR."""
    stem = graph_ir.asset_file_stem(path)
    extensions = ("dds",) if texture.get_class().get_name() == "VolumeTexture" else ("png", "exr")
    for extension in extensions:
        file_path = os.path.join(staging_directory, f"{stem}.{extension}")
        task = unreal.AssetExportTask()
        task.object = texture
        task.filename = file_path
        task.automated = True
        task.prompt = False
        task.replace_identical = True
        if unreal.Exporter.run_asset_export_task(task) and os.path.isfile(file_path):
            return file_path
    raise RuntimeError(f"UE could not export the source pixels of {path} as {', '.join(extensions).upper()} (no source data?).")


def _collect_textures(
    graphs: List[Dict[str, Any]],
    extra_paths: Iterable[str],
    staging_directory: str,
) -> Tuple[Dict[str, Any], Dict[str, str]]:
    paths = sorted({path for graph in graphs for path in graph_ir.texture_paths(graph)} | set(extra_paths))
    textures: Dict[str, Any] = {}
    files: Dict[str, str] = {}
    failures: List[str] = []
    for path in paths:
        try:
            texture = unreal.load_asset(path)
            if texture is None:
                raise RuntimeError(f"Could not load texture {path!r}.")
            textures[path] = _texture_info(texture)
            files[path] = _export_texture_source(path, texture, staging_directory)
        except Exception as error:
            failures.append(str(error))
    if failures:
        raise RuntimeError("Texture export failed:\n  " + "\n  ".join(failures))
    return textures, files


def _resolve_asset(value: Any) -> Any:
    if isinstance(value, str):
        value = unreal.load_asset(value)
    elif callable(getattr(value, "get_asset", None)):
        value = value.get_asset()
    if value is None or not callable(getattr(value, "get_class", None)):
        raise TypeError("Pass an asset, an asset path, or select exactly one asset.")
    return value


def _resolve_material(value: Any) -> Any:
    value = _resolve_asset(value)
    if value.get_class().get_name() != "Material":
        raise TypeError("Expected a Material asset; export a Material Instance with export_material_instance().")
    return value


def _resolve_instance(value: Any) -> Any:
    value = _resolve_asset(value)
    if value.get_class().get_name() != "MaterialInstanceConstant":
        raise TypeError(f"Expected a MaterialInstanceConstant, got {value.get_class().get_name()}.")
    return value


def _selected_asset() -> Any:
    selected = unreal.EditorUtilityLibrary.get_selected_assets()
    if len(selected) != 1:
        raise TypeError("Select exactly one asset or pass its asset path.")
    return selected[0]


def _collect_functions(
    root: Dict[str, Any],
    value_types: Optional[Dict[str, Any]],
) -> Tuple[Dict[str, Dict[str, Any]], Dict[str, str]]:
    functions: Dict[str, Dict[str, Any]] = {}
    classes: Dict[str, str] = {}
    references, unresolved = graph_ir.function_references(root)
    owners = {path: root["owner"] for path in references}
    if unresolved:
        raise RuntimeError(f"{root['owner']}: function call nodes without a function reference: {unresolved}")
    pending = list(references)
    while pending:
        path = pending.pop(0)
        if path in functions:
            continue
        function = unreal.load_asset(path)
        if function is None:
            raise RuntimeError(f"Could not load material function {path!r} referenced by {owners[path]}.")
        graph = graph_ir.build_raw(_graph_semantics(function), value_types)
        functions[path] = graph
        classes[path] = function.get_class().get_name()
        nested, unresolved = graph_ir.function_references(graph)
        if unresolved:
            raise RuntimeError(f"{path}: function call nodes without a function reference: {unresolved}")
        for reference in nested:
            owners.setdefault(reference, path)
            pending.append(reference)
    return functions, classes


def _instance_chain(instance: Any) -> Tuple[List[Any], Any]:
    """The instance and its parents, leaf first, plus the root Material they end in."""
    chain: List[Any] = []
    current = instance
    while current is not None and current.get_class().get_name() != "Material":
        if current.get_class().get_name() != "MaterialInstanceConstant":
            raise RuntimeError(f"{current.get_path_name()} is a {current.get_class().get_name()}, which cannot be exported.")
        chain.append(current)
        current = current.get_editor_property("parent")
    if current is None:
        raise RuntimeError(f"{instance.get_path_name()} has a parent chain that does not end in a Material.")
    return chain, current


def _base_property_overrides(instance: Any) -> Tuple[Dict[str, Any], List[str]]:
    overrides = instance.get_editor_property("base_property_overrides")
    supported: Dict[str, Any] = {}
    flags = set()
    for name, (flag, value_name) in _SUPPORTED_BASE_OVERRIDES.items():
        flags.add(flag)
        if overrides.get_editor_property(flag):
            value = overrides.get_editor_property(value_name)
            supported[name] = value if isinstance(value, (bool, float, int)) else _enum_name(value)

    unsupported = sorted(
        name for name in dir(overrides)
        if name.startswith("override_") and name not in flags
        and not callable(getattr(overrides, name)) and getattr(overrides, name))
    return supported, unsupported


def _effective_value(instance: Any, parameter: Any) -> Any:
    library = unreal.MaterialEditingLibrary
    if parameter.kind == "float":
        return library.get_material_instance_scalar_parameter_value(instance, parameter.ue_name)
    if parameter.kind == "bool":
        return library.get_material_instance_static_switch_parameter_value(instance, parameter.ue_name)
    if parameter.kind == "vector":
        color = library.get_material_instance_vector_parameter_value(instance, parameter.ue_name)
        return [color.r, color.g, color.b, color.a]
    texture = library.get_material_instance_texture_parameter_value(instance, parameter.ue_name)
    return texture.get_path_name() if texture is not None else ""


def _instance_document(instance: Any, root_path: str, parameters: List[Any]) -> Dict[str, Any]:
    chain, root = _instance_chain(instance)
    if root.get_path_name() != root_path:
        raise RuntimeError(f"{instance.get_path_name()} belongs to {root.get_path_name()}, not {root_path}.")
    effective = {parameter.ue_name: _effective_value(instance, parameter) for parameter in parameters}
    per_instance = [_base_property_overrides(item) for item in chain]
    return instances.build_instance_doc(
        owner=instance.get_path_name(), parent=root_path, chain=[item.get_path_name() for item in chain],
        overrides=instances.flatten_overrides(parameters, effective),
        base_properties=instances.merge_base_overrides([supported for supported, _ in per_instance]),
        unsupported_base_properties=sorted({name for _, unsupported in per_instance for name in unsupported}))


def _export(material: Any, instance_assets: List[Any], output_directory: str) -> str:
    value_types, value_types_manifest = _value_types(material)
    root = graph_ir.build_raw(_graph_semantics(material), value_types)
    functions, function_classes = _collect_functions(root, value_types)

    documents: Dict[str, Dict[str, Any]] = {}
    if instance_assets:
        graphs = {graph_ir.MATERIAL_LABEL: graph_ir.Graph(graph_ir.MATERIAL_LABEL, root),
                  **{path: graph_ir.Graph(path, graph) for path, graph in functions.items()}}
        found = params.collect_parameters(graph_ir.Export("", "", {}, graphs), rules.Rulebook.load_default())
        if found.errors:
            raise RuntimeError("Parameter collection failed:\n  " + "\n  ".join(found.errors))
        for instance in instance_assets:
            documents[instance.get_path_name()] = _instance_document(instance, root["owner"], found.parameters)

    staging_directory = tempfile.mkdtemp(prefix="MaterialGraphExportV2_")
    try:
        textures, texture_files = _collect_textures(
            [root, *functions.values()], instances.texture_overrides(documents.values()), staging_directory)
        manifest: Dict[str, Any] = {
            "owner": root["owner"],
            "ue": str(unreal.SystemLibrary.get_engine_version()),
            "bridge": {"version": str(_bridge().get_bridge_version())},
            "valueTypes": value_types_manifest,
            "functionClasses": function_classes,
            "textures": textures,
        }
        hlsl: Optional[Dict[str, Any]] = _hlsl(material)
        if "error" in hlsl:
            manifest["hlsl"] = {"error": hlsl["error"]}
            hlsl = None

        if output_directory:
            directory = output_directory
        else:
            package_path = material.get_path_name().split(".", 1)[0].strip("/")
            segments = [segment for segment in package_path.split("/") if segment] or [material.get_name()]
            directory = os.path.join(
                os.path.abspath(unreal.Paths.project_saved_dir()), "HyperEngineExports", "Materials", *segments)
        graph_ir.write_export(directory, root, functions, manifest, hlsl, texture_files, documents)
        unreal.log(f"[export_material_graph] Wrote {directory} ({len(documents)} instance(s))")
        return directory
    finally:
        shutil.rmtree(staging_directory, ignore_errors=True)


def export_material(material_or_path: Any = "", output_directory: str = "", instances: Iterable[Any] = ()) -> str:
    """Export one Material; every instance in `instances` must belong to it. Instances exported earlier are kept."""
    material = _resolve_material(material_or_path if material_or_path else _selected_asset())
    return _export(material, [_resolve_instance(item) for item in instances], output_directory)


def _export_batch(materials: Iterable[Any], instances: Iterable[Any], output_directory: str) -> List[str]:
    roots: Dict[str, Tuple[Any, Dict[str, Any]]] = {}
    for material in materials:
        roots.setdefault(material.get_path_name(), (material, {}))
    for instance in instances:
        _, root = _instance_chain(instance)
        roots.setdefault(root.get_path_name(), (root, {}))[1][instance.get_path_name()] = instance
    if len(roots) > 1 and output_directory:
        raise ValueError("output_directory can only be given when everything shares one root Material.")
    if len(roots) == 1:
        root, items = next(iter(roots.values()))
        return [_export(root, list(items.values()), output_directory)]

    directories: List[str] = []
    failures: List[str] = []
    for path, (root, items) in roots.items():
        try:
            directories.append(_export(root, list(items.values()), output_directory))
        except Exception as error:
            failures.append(f"{path}: {error}")
    if failures:
        raise RuntimeError(f"{len(failures)} of {len(roots)} Material(s) failed to export; {len(directories)} succeeded.\n  "
                           + "\n  ".join(failures))
    return directories


def export_materials(materials_or_paths: Iterable[Any], output_directory: str = "") -> List[str]:
    """Export several Materials, each once, without instances; one failing Material does not stop the others."""
    return _export_batch([_resolve_material(item) for item in materials_or_paths], [], output_directory)


def export_material_instances(instances_or_paths: Iterable[Any], output_directory: str = "") -> List[str]:
    """Export Material Instances; each root Material is exported once however many of its instances are given."""
    return _export_batch([], [_resolve_instance(item) for item in instances_or_paths], output_directory)


def export_material_instance(instance_or_path: Any = "", output_directory: str = "") -> str:
    instance = instance_or_path if instance_or_path else _selected_asset()
    return export_material_instances([instance], output_directory)[0]


def export_selected(output_directory: str = "") -> List[str]:
    """Export what is selected in the Content Browser: Materials, Material Instances, or both."""
    selected = [_resolve_asset(item) for item in unreal.EditorUtilityLibrary.get_selected_assets()]
    if not selected:
        raise TypeError("Select at least one Material or Material Instance.")
    unsupported = [f"{item.get_path_name()} ({item.get_class().get_name()})" for item in selected
                   if item.get_class().get_name() not in ("Material", "MaterialInstanceConstant")]
    if unsupported:
        raise TypeError("Only Materials and Material Instances can be exported; unsupported selection: " + ", ".join(unsupported))
    return _export_batch([item for item in selected if item.get_class().get_name() == "Material"],
                         [item for item in selected if item.get_class().get_name() == "MaterialInstanceConstant"],
                         output_directory)


if __name__ == "__main__":
    export_selected()
