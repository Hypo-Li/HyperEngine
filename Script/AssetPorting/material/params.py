"""Collect the parameters of a raw export and derive how each one is declared on the engine side."""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional, Set, Tuple

from audit import live_nodes
from graph_ir import Export, active_outputs
from rules import Rulebook

DEFAULT_SORT_PRIORITY = 32
_CHANNEL_PINS = {"RGB": "rgb", "RGBA": "rgba", "R": "r", "G": "g", "B": "b", "A": "a"}
_SAMPLER_SOURCES = {
    "SSM_FromTextureAsset": None,
    "SSM_Wrap_WorldGroupSettings": {"address": "repeat"},
    "SSM_Clamp_WorldGroupSettings": {"address": "clamp"},
}


@dataclass
class Parameter:
    ue_name: str
    name: str
    kind: str
    default: Any = None
    texture: str = ""
    font: str = ""
    group: str = ""
    sort_priority: int = DEFAULT_SORT_PRIORITY
    sampler: Optional[Dict[str, str]] = None
    reads_alpha: bool = True
    channels: str = ""


@dataclass
class PrivateTexture:
    name: str
    texture: str
    sampler: Optional[Dict[str, str]] = None
    channels: str = ""


@dataclass
class ParameterSet:
    parameters: List[Parameter] = field(default_factory=list)
    private_textures: List[PrivateTexture] = field(default_factory=list)
    errors: List[str] = field(default_factory=list)
    conflicts: List[Tuple[str, str]] = field(default_factory=list)


def sanitize_name(ue_name: str) -> str:
    name = re.sub(r"[^A-Za-z0-9_]+", "", ue_name)
    if not name:
        raise ValueError(f"Parameter name {ue_name!r} has no characters usable in a shader identifier.")
    return "_" + name if name[0].isdigit() else name


def sanitize_parameter_name(ue_name: str) -> str:
    """Convert a UE parameter name into an UpperCamelCase shader identifier."""
    parts = [part for part in re.split(r"[^A-Za-z0-9]+", ue_name) if part]
    if not parts:
        raise ValueError(f"Parameter name {ue_name!r} has no characters usable in a shader identifier.")
    name = "".join(part[0].upper() + part[1:] for part in parts)
    return "_" + name if name[0].isdigit() else name


def sampler_override(sampler_source: str) -> Optional[Dict[str, str]]:
    if sampler_source not in _SAMPLER_SOURCES:
        raise ValueError(f"Unsupported UE sampler source {sampler_source!r}; extend _SAMPLER_SOURCES in params.py.")
    return _SAMPLER_SOURCES[sampler_source]


def node_prop(graph: Dict[str, Any], node: Dict[str, Any], key: str) -> Any:
    if key in node["props"]:
        return node["props"][key]
    return graph.get("classes", {}).get(node["class"], {}).get(key)


def _edge_channels(names: List[str], pin: Any, swizzle: str) -> Optional[Set[str]]:
    if swizzle:
        return set(swizzle.lower())
    index = pin if isinstance(pin, int) else (names.index(pin) if pin in names else -1)
    if not 0 <= index < len(names):
        return None
    if names[index].upper() in _CHANNEL_PINS:
        return set(_CHANNEL_PINS[names[index].upper()])
    if len(names) == 6:
        return set({0: "rgb", 5: "rgba"}.get(index, "rgba"[index - 1] if 1 <= index <= 4 else ""))
    return None


def _consumer_channels(graph: Dict[str, Any], node_id: str) -> List[Optional[Set[str]]]:
    """Channels read by every edge leaving node_id; None marks an edge whose channels are unknown."""
    names = graph["nodes"][node_id]["out"]
    channels: List[Optional[Set[str]]] = []
    for node in graph["nodes"].values():
        for entry in node["in"]:
            if entry.get("from", [None])[0] == node_id:
                channels.append(_edge_channels(names, entry["from"][1], entry.get("swizzle", "")))
    for endpoint in active_outputs(graph).values():
        if endpoint["from"][0] == node_id:
            channels.append(_edge_channels(names, endpoint["from"][1], endpoint.get("swizzle", "")))
    return channels


def reads_alpha(graph: Dict[str, Any], node_id: str) -> bool:
    return any(channels is None or "a" in channels for channels in _consumer_channels(graph, node_id))


def channels_read(graph: Dict[str, Any], node_id: str) -> str:
    edges = _consumer_channels(graph, node_id)
    if any(channels is None for channels in edges):
        return "all (unknown consumer)"
    used = set().union(*edges) if edges else set()
    return "+".join(letter.upper() for letter in "rgba" if letter in used) or "none"


def collect_parameters(export: Export, rulebook: Rulebook) -> ParameterSet:
    result = ParameterSet()
    seen: Dict[str, Parameter] = {}
    for label, graph_wrapper in export.graphs.items():
        graph = graph_wrapper.data
        live = live_nodes(graph, rulebook)
        for node_id in sorted(live):
            node = graph["nodes"][node_id]
            rule = rulebook.get(node["class"])
            if rule is None:
                continue
            location = f"{label}:{node_id}"
            is_atlas_row = node["class"] == "CurveAtlasRowParameter"
            is_font_node = node["class"] in ("FontSample", "FontSampleParameter")
            kind = "float" if is_atlas_row else ("font" if is_font_node else rule.get("paramType"))
            texture_path = node_prop(graph, node, "Texture")
            texture_info = export.manifest.get("textures", {}).get(texture_path, {})
            if kind == "texture2d" and texture_info.get("dimension") == "3d":
                kind = "texture3d"
            if kind is None or is_atlas_row:
                texture = node_prop(graph, node, "Texture") or (
                    node["props"].get("Atlas") if is_atlas_row else None)
                known = any(private.texture == texture for private in result.private_textures)
                if (rule["kind"] == "texture" or is_atlas_row) and isinstance(texture, str) and texture.startswith("/") and not known:
                    result.private_textures.append(PrivateTexture(
                        name=sanitize_name(texture.rsplit("/", 1)[-1].split(".", 1)[0]),
                        texture=texture,
                        sampler=_sampler_of(graph, node, location, result),
                        channels=channels_read(graph, node_id)))
                if not is_atlas_row:
                    continue

            ue_name = node_prop(graph, node, "ParameterName")
            if is_font_node and not ue_name:
                font_path = node_prop(graph, node, "Font")
                ue_name = (font_path.rsplit("/", 1)[-1].split(".", 1)[0]
                           if isinstance(font_path, str) and font_path.startswith("/") else "Font")
            group = node_prop(graph, node, "Group")
            parameter = Parameter(
                ue_name=str(ue_name), name=_safe_name(str(ue_name), location, result), kind=kind,
                default=node_prop(graph, node, "AtlasCurveIndex" if is_atlas_row else "DefaultValue"),
                group="" if group in (None, "None") else str(group),
                sort_priority=int(node_prop(graph, node, "SortPriority") or DEFAULT_SORT_PRIORITY))
            if kind == "vector":
                parameter.reads_alpha = reads_alpha(graph, node_id)
            if kind == "font":
                font_path = node_prop(graph, node, "Font")
                parameter.font = font_path if isinstance(font_path, str) else ""
            if kind in ("texture2d", "texture3d"):
                texture = node_prop(graph, node, "Texture")
                if not isinstance(texture, str) or not texture.startswith("/"):
                    result.errors.append(f"{location}: texture parameter {ue_name!r} has no texture assigned")
                    continue
                parameter.texture = texture
                parameter.sampler = _sampler_of(graph, node, location, result)
                parameter.channels = channels_read(graph, node_id)

            previous = seen.get(parameter.ue_name)
            if previous is None:
                seen[parameter.ue_name] = parameter
                result.parameters.append(parameter)
            elif (previous.kind, previous.default, previous.texture, previous.font) != (parameter.kind, parameter.default, parameter.texture, parameter.font):
                result.conflicts.append((parameter.name, f"{location}: parameter {parameter.ue_name!r} is declared again with a different type, default or texture"))
            else:
                previous.reads_alpha = previous.reads_alpha or parameter.reads_alpha

    shader_names: Dict[str, str] = {}
    for item in [*result.parameters, *result.private_textures]:
        ue_label = getattr(item, "ue_name", item.name)
        if item.name in shader_names and shader_names[item.name] != ue_label:
            result.errors.append(f"{ue_label!r} and {shader_names[item.name]!r} both become the shader name {item.name!r}")
        shader_names[item.name] = ue_label
    return result


def _safe_name(ue_name: str, location: str, result: ParameterSet) -> str:
    try:
        return sanitize_parameter_name(ue_name)
    except ValueError as error:
        result.errors.append(f"{location}: {error}")
        return ue_name


def _sampler_of(graph: Dict[str, Any], node: Dict[str, Any], location: str, result: ParameterSet) -> Optional[Dict[str, str]]:
    source = node_prop(graph, node, "SamplerSource")
    try:
        return sampler_override(source) if source is not None else None
    except ValueError as error:
        result.errors.append(f"{location}: {error}")
        return None
