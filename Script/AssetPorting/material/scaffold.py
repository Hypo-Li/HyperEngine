"""Build an AssetCreator spec from a raw export and the material source written for it."""

from __future__ import annotations

import os
import re
from typing import Any, Dict, List, Optional, Set, Tuple

import textures
from attributes import AttributeResolutionError, connected_attributes
from graph_ir import Export, active_outputs, asset_file_stem
from params import Parameter, PrivateTexture, collect_parameters
from rules import Rulebook

_DOMAIN = {"MD_Surface": "surface", "MD_DeferredDecal": "decal", "MD_PostProcess": "post_process",
           "MD_UI": "user_interface", "MD_Volume": "volume"}
_BLEND = {"BLEND_Opaque": "opaque", "BLEND_Masked": "masked", "BLEND_Translucent": "translucent",
          "BLEND_Additive": "additive", "BLEND_Modulate": "multiply"}
_SHADING = {"MSM_Unlit": "unlit", "MSM_DefaultLit": "standard", "MSM_ClearCoat": "clear_coat", "MSM_Cloth": "sheen"}


class ScaffoldError(Exception):
    def __init__(self, errors: List[str]) -> None:
        super().__init__("\n".join(errors))
        self.errors = list(errors)


def source_tokens(source_text: str) -> Set[str]:
    text = re.sub(r"/\*.*?\*/", " ", source_text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    return set(re.findall(r"[A-Za-z_][A-Za-z0-9_]*", text))


def _lookup(table: Dict[str, str], value: Any, what: str, errors: List[str]) -> str:
    folded = {key.upper(): result for key, result in table.items()}
    if str(value).upper() not in folded:
        errors.append(f"UE {what} {value!r} has no engine equivalent; pass an explicit override.")
        return ""
    return folded[str(value).upper()]


def _material_value(root: Dict[str, Any], key: str) -> Any:
    return root.get("materialProps", {}).get(key, root.get("materialDefaults", {}).get(key))


def material_settings(
    root: Dict[str, Any], overrides: Dict[str, str], errors: List[str], notes: List[str], connected: Set[str],
) -> Dict[str, Any]:
    settings: Dict[str, Any] = {}
    settings["domain"] = overrides.get("domain") or _lookup(_DOMAIN, _material_value(root, "MaterialDomain"), "material domain", errors)
    settings["blend"] = overrides.get("blend") or _lookup(_BLEND, _material_value(root, "BlendMode"), "blend mode", errors)
    if "ShadingModel" in connected:
        settings["shading"] = overrides.get("shading") or "from_material"
    else:
        settings["shading"] = overrides.get("shading") or _lookup(_SHADING, _material_value(root, "ShadingModel"), "shading model", errors)
    for key in ("domain", "blend", "shading"):
        if overrides.get(key):
            notes.append(f"{key} was set by the command line, not taken from the UE material.")

    settings["doubleSided"] = bool(_material_value(root, "TwoSided"))
    if settings["blend"] == "masked":
        settings["alphaCutoff"] = _material_value(root, "OpacityMaskClipValue")
        if _material_value(root, "DitherOpacityMask"):
            settings["ditherOpacityMask"] = True
    if _material_value(root, "bTangentSpaceNormal") is False:
        settings["tangentSpaceNormal"] = False
    if "Anisotropy" in connected:
        settings["anisotropic"] = True
    return settings


def _sort_key_group(root: Dict[str, Any]):
    priorities = {group["name"]: group["sortPriority"] for group in root.get("parameterGroups", [])}
    return lambda name: (priorities.get(name, 0), name.lower(), name)


def _sampler_spec(sampler: Optional[Dict[str, str]]) -> Optional[Dict[str, str]]:
    return dict(sampler) if sampler else None


def _parameter_spec(parameter: Parameter, texture_assets: Dict[str, str]) -> Dict[str, Any]:
    spec: Dict[str, Any] = {"name": parameter.name}
    if parameter.kind == "float":
        spec.update(type="float", default=parameter.default)
    elif parameter.kind == "bool":
        spec.update(type="bool", default=bool(parameter.default))
    elif parameter.kind == "vector":
        if parameter.reads_alpha:
            spec.update(type="float4", default=list(parameter.default[:4]))
        else:
            spec.update(type="float3", default=list(parameter.default[:3]))
    elif parameter.kind == "font":
        default_font = parameter.font if parameter.font.startswith(("Project/", "Engine/")) else "Engine/msyh"
        spec.update(type="font", font=default_font)
    else:
        spec.update(type=parameter.kind, texture=texture_assets[parameter.texture])
        if parameter.sampler:
            spec["sampler"] = _sampler_spec(parameter.sampler)
    if parameter.group:
        spec["group"] = parameter.group
    return spec


def _instance_specs(
    export: Export,
    documents: Dict[str, Dict[str, Any]],
    ordered: List[Parameter],
    texture_assets: Dict[str, str],
    parent_asset: str,
    parent_blend: str,
    directory: str,
    on_exists: str,
    errors: List[str],
    report: List[str],
) -> List[Dict[str, Any]]:
    by_name = {p.ue_name: p for p in ordered}
    rank = {p.ue_name: index for index, p in enumerate(ordered)}
    specs: List[Dict[str, Any]] = []
    stems: Dict[str, str] = {}
    for owner, document in sorted(documents.items()):
        stem = asset_file_stem(owner)
        if stem in stems:
            errors.append(f"instances {stems[stem]} and {owner} share the asset name {stem!r}")
            continue
        stems[stem] = owner
        if document["parent"] != export.manifest["owner"]:
            errors.append(f"instance {owner} belongs to {document['parent']}, not {export.manifest['owner']}")
            continue
        if document.get("unsupportedBaseProperties"):
            errors.append(f"instance {owner} overrides base properties the engine cannot override: "
                          f"{', '.join(document['unsupportedBaseProperties'])}")
            continue

        entries: List[Tuple[int, Dict[str, Any]]] = []
        ignored: List[str] = []
        for ue_name, value in document["scalar"].items():
            _add_override(entries, ignored, by_name, rank, ue_name, lambda p: {"type": "float", "value": value})
        for ue_name, value in document["staticSwitch"].items():
            _add_override(entries, ignored, by_name, rank, ue_name, lambda p: {"type": "bool", "value": bool(value)})
        for ue_name, value in document["vector"].items():
            _add_override(entries, ignored, by_name, rank, ue_name,
                          lambda p: {"type": "float4", "value": value[:4]} if p.reads_alpha else {"type": "float3", "value": value[:3]})
        for ue_name, path in document["texture"].items():
            _add_override(entries, ignored, by_name, rank, ue_name,
                          lambda p: {"type": p.kind, "texture": texture_assets[path],
                                     **({"sampler": dict(p.sampler)} if p.sampler else {})})

        spec: Dict[str, Any] = {"asset": f"{directory}/{stem}", "parent": parent_asset}
        base = document.get("baseProperties", {})
        if "BlendMode" in base:
            blend = _lookup(_BLEND, base["BlendMode"], "instance blend mode", errors)
            if blend and blend != parent_blend:
                errors.append(f"instance {owner} requires {blend} blending, but {parent_asset} uses {parent_blend}. "
                              f"Use a separate {blend} material template for this instance.")
                continue
        if "OpacityMaskClipValue" in base:
            spec["alphaCutoff"] = base["OpacityMaskClipValue"]
        if "TwoSided" in base:
            spec["doubleSided"] = bool(base["TwoSided"])
        spec["parameters"] = [entry for _, entry in sorted(entries, key=lambda item: item[0])]
        spec["onExists"] = on_exists
        specs.append(spec)
        report.append(f"instance {owner} -> {spec['asset']}: {len(spec['parameters'])} parameter override(s)")
        report.extend(f"  ignored override of {name!r}: not a parameter of the generated template" for name in ignored)
    return specs


def _add_override(entries, ignored, by_name, rank, ue_name, make) -> None:
    parameter = by_name.get(ue_name)
    if parameter is None:
        ignored.append(ue_name)
        return
    entries.append((rank[ue_name], {"name": parameter.name, **make(parameter)}))


def build_spec(
    export: Export,
    rulebook: Rulebook,
    *,
    asset: str,
    texture_dir: str,
    source_text: Optional[str] = None,
    source_file: str = "",
    overrides: Optional[Dict[str, str]] = None,
    private_names: Optional[Dict[str, str]] = None,
    on_exists: str = "error",
    instances: Optional[Dict[str, Dict[str, Any]]] = None,
    instance_dir: str = "",
) -> Tuple[Dict[str, Any], List[str]]:
    """Return (spec, report lines); raises ScaffoldError listing every problem."""
    overrides = overrides or {}
    root = export.graphs["Material"].data
    found = collect_parameters(export, rulebook)
    errors = list(found.errors)
    report: List[str] = []

    renamed: Set[str] = set()
    for private in found.private_textures:
        stem = asset_file_stem(private.texture)
        if stem in (private_names or {}):
            private.name = private_names[stem]
            renamed.add(stem)
    for stem in sorted(set(private_names or {}) - renamed):
        errors.append(f"--private-name {stem}: no private texture with that asset name")
    taken = {p.name for p in found.parameters}
    errors.extend(f"private texture name {p.name!r} collides with a parameter" for p in found.private_textures if p.name in taken)

    tokens = source_tokens(source_text) if source_text is not None else None

    def used(name: str, texture: bool = False, font: bool = False) -> bool:
        if tokens is None:
            return True
        return (name in tokens
                or (texture and (name + "Texture" in tokens or name + "Sampler" in tokens))
                or (font and any(name + suffix in tokens for suffix in ("Texture", "Sampler", "SdfType", "SpreadUv"))))

    errors.extend(message for name, message in found.conflicts if used(name))
    kept =[p for p in found.parameters if used(p.name, p.kind in ("texture2d", "texture3d"), p.kind == "font")]
    kept_private = [p for p in found.private_textures if used(p.name, True)]
    dropped = [p for p in found.parameters if p not in kept]
    dropped_private = [p for p in found.private_textures if p not in kept_private]

    notes: List[str] = []
    texture_table = export.manifest.get("textures", {})
    texture_assets: Dict[str, str] = {}
    texture_specs: List[Dict[str, Any]] = []
    stems: Dict[str, str] = {}
    kept_names = {p.ue_name for p in kept}
    override_textures = [path for document in (instances or {}).values()
                         for name, path in document["texture"].items() if name in kept_names]
    wanted = [p.texture for p in kept if p.kind in ("texture2d", "texture3d")] + [p.texture for p in kept_private] + override_textures
    reads: Dict[str, List[bool]] = {}
    for p in kept:
        if p.kind in ("texture2d", "texture3d"):
            reads.setdefault(p.texture, []).append(p.channels == "R")
    for p in kept_private:
        reads.setdefault(p.texture, []).append(p.channels == "R")
    by_ue_name = {p.ue_name: p for p in kept if p.kind in ("texture2d", "texture3d")}
    for document in (instances or {}).values():
        for name, path in document["texture"].items():
            if name in by_ue_name:
                reads.setdefault(path, []).append(by_ue_name[name].channels == "R")
    for ue_path in dict.fromkeys(wanted):
        info = texture_table.get(ue_path)
        if info is None or "file" not in info:
            errors.append(f"texture {ue_path} has no exported source file in the manifest")
            continue
        stem = asset_file_stem(ue_path)
        if stem in stems:
            errors.append(f"textures {stems[stem]} and {ue_path} share the asset name {stem!r}")
            continue
        stems[stem] = ue_path
        texture_assets[ue_path] = f"{texture_dir.rstrip('/')}/{stem}"
        source_path = os.path.abspath(os.path.join(export.data_directory, info["file"]))
        try:
            settings = textures.import_settings(ue_path, info, source_path, notes, all(reads.get(ue_path, [False])))
        except ValueError as error:
            errors.append(str(error))
            continue
        texture_specs.append({"asset": texture_assets[ue_path], "source": source_path, **settings, "onExists": "skip"})

    connected = set(active_outputs(root))
    try:
        attributes = connected_attributes(export, rulebook)
    except AttributeResolutionError as error:
        errors.append(str(error))
        attributes = None
    if attributes is not None:
        connected = attributes
        notes.append("the material uses Material Attributes; connected attributes: " + ", ".join(sorted(attributes)))
    settings = material_settings(root, overrides, errors, notes, connected)
    if errors:
        raise ScaffoldError(errors)

    group_key = _sort_key_group(root)
    groups = sorted({p.group for p in kept if p.group}, key=group_key)
    group_rank = {name: index for index, name in enumerate(groups)}
    ordered = sorted(kept, key=lambda p: (group_rank.get(p.group, len(groups)), p.sort_priority, p.ue_name.lower(), p.ue_name))

    material: Dict[str, Any] = {"asset": asset, **settings}
    if settings["domain"] == "volume" and any(node["class"] in ("CloudSampleAttribute", "VolumetricAdvancedMaterialInput", "VolumetricAdvancedMaterialOutput") for node in root["nodes"].values()):
        material["usage"] = "volumetric_cloud"
    if source_file:
        material["sourceFile"] = source_file
    material["groups"] = groups
    material["parameters"] = [_parameter_spec(p, texture_assets) for p in ordered]
    if kept_private:
        material["privateTextures"] = [
            {"name": p.name, "texture": texture_assets[p.texture], **({"sampler": p.sampler} if p.sampler else {})}
            for p in kept_private]
    material["onExists"] = on_exists

    instance_specs: List[Dict[str, Any]] = []
    instance_report: List[str] = []
    if instances:
        directory = instance_dir.rstrip("/") or asset.rsplit("/", 1)[0]
        instance_specs = _instance_specs(export, instances, ordered, texture_assets, asset, settings["blend"],
                                         directory, on_exists, errors, instance_report)
        if errors:
            raise ScaffoldError(errors)

    report.insert(0, f"{asset}: {len(ordered)} parameter(s), {len(kept_private)} private texture(s), {len(texture_specs)} texture(s)")
    for p in ordered:
        detail = {"float": "float", "bool": "bool", "texture2d": "texture2d", "texture3d": "texture3d",
                  "font": "font", "vector": "float4" if p.reads_alpha else "float3"}[p.kind]
        extra = f" reads {p.channels}" if p.kind in ("texture2d", "texture3d") else ""
        report.append(f"  {p.ue_name!r} -> {p.name}  {detail}  group={p.group or '-'}{extra}")
    for p in kept_private:
        report.append(f"  private texture {p.name} reads {p.channels}")
    for p in dropped:
        report.append(f"  dropped (not referenced by the source): {p.ue_name!r} -> {p.name}")
    for p in dropped_private:
        report.append(f"  dropped private texture (not referenced by the source): {p.name}; rename it with --private-name {asset_file_stem(p.texture)}=<ShaderName>")
    report.extend(f"  note: {note}" for note in notes)
    report.extend(instance_report)

    spec: Dict[str, Any] = {"textures": texture_specs, "materials": [material]}
    if instance_specs:
        spec["instances"] = instance_specs
    return spec, report
