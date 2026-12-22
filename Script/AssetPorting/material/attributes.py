"""Which material attributes are connected when a material uses Material Attributes."""

from __future__ import annotations

import re
from typing import Any, Dict, List, Optional, Set, Tuple

from graph_ir import MATERIAL_ATTRIBUTES_OUTPUT, MATERIAL_LABEL, Export, active_outputs
from params import node_prop
from rules import Rulebook, chosen_pin

_CALL_LABEL_SUFFIX = re.compile(r"^(.*) \([A-Za-z0-9]+\)$")
_MAX_DEPTH = 200

Stack = Tuple[Tuple[str, str], ...]


class AttributeResolutionError(Exception):
    pass


def connected_attributes(export: Export, rulebook: Rulebook) -> Optional[Set[str]]:
    """Attribute names the root material connects, or None when it does not use Material Attributes.

    Follows aliases, constant switches and function calls from the MaterialAttributes output down to the
    MakeMaterialAttributes node that built the bundle; raises AttributeResolutionError where it cannot.
    """
    root = export.graphs[MATERIAL_LABEL].data
    endpoint = active_outputs(root).get(MATERIAL_ATTRIBUTES_OUTPUT)
    if endpoint is None:
        return None
    return _resolve(export, rulebook, MATERIAL_LABEL, endpoint["from"], (), 0)


def _first_source(node: Dict[str, Any]) -> Optional[List[Any]]:
    return next((entry["from"] for entry in node["in"] if "from" in entry), None)


def _follow(export: Export, rulebook: Rulebook, label: str, source: Optional[List[Any]], stack: Stack, depth: int) -> Set[str]:
    return set() if source is None else _resolve(export, rulebook, label, source, stack, depth + 1)


def _resolve(export: Export, rulebook: Rulebook, label: str, source: List[Any], stack: Stack, depth: int) -> Set[str]:
    if depth > _MAX_DEPTH:
        raise AttributeResolutionError(f"{label}: the attribute chain is longer than {_MAX_DEPTH} nodes")
    graph = export.graphs[label].data
    node_id, pin = source
    node = graph["nodes"][node_id]
    node_class = node["class"]
    rule = rulebook.get(node_class) or {}

    if node_class == "MakeMaterialAttributes":
        return {entry["pin"] for entry in node["in"] if "from" in entry}
    if rule.get("kind") == "alias":
        if node_class == "NamedRerouteUsage":
            declaration = node["props"].get("Declaration", {}).get("ref")
            node = graph["nodes"][declaration]
        return _follow(export, rulebook, label, _first_source(node), stack, depth)
    if rule.get("kind") == "choose":
        chosen = chosen_pin(node, rule)
        entry = next((item for item in node["in"] if item["pin"] == chosen and "from" in item), None)
        return _follow(export, rulebook, label, entry["from"] if entry else None, stack, depth)
    if rule.get("kind") == "select":
        pins = (rule["true"], rule["false"])
        result: Set[str] = set()
        for entry in node["in"]:
            if entry["pin"] in pins and "from" in entry:
                result |= _resolve(export, rulebook, label, entry["from"], stack, depth + 1)
        return result
    if node_class == "MaterialFunctionCall":
        return _through_call(export, rulebook, label, node_id, node, pin, stack, depth)
    if node_class == "FunctionInput":
        return _through_input(export, rulebook, label, node, stack, depth)
    raise AttributeResolutionError(f"{label}: {node_class} {node_id} is not understood in a Material Attributes chain")


def _through_call(export: Export, rulebook: Rulebook, label: str, node_id: str, node: Dict[str, Any],
                  pin: Any, stack: Stack, depth: int) -> Set[str]:
    callee_path = node["props"].get("MaterialFunction", "")
    callee = export.graphs.get(callee_path)
    if callee is None:
        raise AttributeResolutionError(f"{label}: function {callee_path!r} of {node_id} was not exported")
    output_name = node["out"][pin] if isinstance(pin, int) and 0 <= pin < len(node["out"]) else pin
    for candidate_id, candidate in sorted(callee.data["nodes"].items()):
        if candidate["class"] == "FunctionOutput" and str(node_prop(callee.data, candidate, "OutputName")) == output_name:
            return _follow(export, rulebook, callee_path, _first_source(candidate), stack + ((label, node_id),), depth)
    raise AttributeResolutionError(f"{callee_path}: no function output named {output_name!r}")


def _through_input(export: Export, rulebook: Rulebook, label: str, node: Dict[str, Any], stack: Stack, depth: int) -> Set[str]:
    data = export.graphs[label].data
    input_name = str(node_prop(data, node, "InputName"))
    if not stack:
        raise AttributeResolutionError(f"{label}: function input {input_name!r} is reached without a call site")
    caller_label, call_id = stack[-1]
    call = export.graphs[caller_label].data["nodes"][call_id]
    for entry in call["in"]:
        match = _CALL_LABEL_SUFFIX.match(entry["pin"])
        if (match.group(1) if match else entry["pin"]) == input_name:
            if "from" in entry:
                return _resolve(export, rulebook, caller_label, entry["from"], stack[:-1], depth + 1)
            break
    preview = next((entry for entry in node["in"] if entry["pin"] == "Preview" and "from" in entry), None)
    if preview is not None and node_prop(data, node, "bUsePreviewValueAsDefault"):
        return _resolve(export, rulebook, label, preview["from"], stack, depth + 1)
    return set()
