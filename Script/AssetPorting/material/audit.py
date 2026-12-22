"""Closure-wide audit of a raw export against the node rulebook."""

from __future__ import annotations

from collections import defaultdict
from typing import Any, Dict, Iterable, List, Set, Tuple

from graph_ir import Diagnostic, Export, active_outputs, dependencies, iter_refs, reachable_from, validate
from rules import Rulebook, chosen_pin

_SEVERITY_ORDER = {"error": 0, "warn": 1, "info": 2}
_SEVERITY_OF_CODE = {"unconsumed-prop": "warn", "generic-node": "info"}
_MESSAGES = {
    "unknown-node-live": "No rule for node type {type}; the node is reachable from an output.",
    "unknown-node-dead": "No rule for node type {type}; the node is not reachable from any output.",
    "unsupported-live": "{type} is unsupported: {detail}",
    "unserialized-live": "Property {detail} of {type} was not serialized by the bridge.",
    "unresolved-implicit-default": "{type} pin {detail} is unconnected, has no reflected default and the rule gives no implicit default.",
    "unconsumed-prop": "Property {detail} of {type} differs from its default but the rule does not account for it.",
    "unruled-prop": "{type} has no rule and its property {detail} differs from the default; add a rule that accounts for it.",
    "generic-node": "No rule for {type}; it is treated as a plain expression (no changed properties, no implicit pins).",
    "unsupported-attribute-live": "{type} carries the material attribute {detail}, which MaterialOutput has no field for.",
    "unsupported-value-live": "{type} has {detail}, which the translation rules do not cover.",
    "texture-meta-missing": "Texture {detail} has no entry in the manifest texture table.",
}


def live_nodes(graph: Dict[str, Any], rulebook: Rulebook) -> Set[str]:
    """Nodes that can affect the result: reachable from an active output, following only the chosen pin of a `choose` node."""
    nodes = graph["nodes"]
    roots = {endpoint["from"][0] for endpoint in active_outputs(graph).values()}
    for node_id, node in nodes.items():
        rule = rulebook.get(node["class"])
        if not node["out"] or (rule is not None and rule["kind"] == "output") \
                or (rule is None and node["class"].endswith("Output")):
            roots.add(node_id)

    def follow(node_id: str, node: Dict[str, Any]) -> List[str]:
        rule = rulebook.get(node["class"])
        if rule is None or rule["kind"] != "choose":
            return dependencies(node)
        pin = chosen_pin(node, rule)
        sources = [entry["from"][0] for entry in node["in"] if entry["pin"] == pin and "from" in entry]
        return sources + list(iter_refs(node["props"]))

    return reachable_from(nodes, roots, follow)


def _unsupported_attribute_uses(
    nodes: Dict[str, Any], node: Dict[str, Any], rulebook: Rulebook,
) -> List[Tuple[str, str]]:
    """(node type, attribute) pairs where a live node feeds or reads an attribute that has no MaterialOutput field."""
    uses: List[Tuple[str, str]] = []
    rule = rulebook.get(node["class"])
    if rule is not None and "attributes" in rule and node["class"].startswith("Make"):
        uses += [(node["class"], entry["pin"]) for entry in node["in"]
                 if "from" in entry and entry["pin"] not in rule["attributes"]]
    for entry in node["in"]:
        source = nodes.get(entry["from"][0]) if "from" in entry else None
        source_rule = rulebook.get(source["class"]) if source else None
        if source_rule is not None and "attributes" in source_rule and source["class"].startswith("Break"):
            attribute = entry["from"][1]
            if isinstance(attribute, int):
                attribute = source["out"][attribute] if 0 <= attribute < len(source["out"]) else ""
            if attribute not in source_rule["attributes"]:
                uses.append((source["class"], str(attribute)))
    return uses


def _default_properties(node: Dict[str, Any]) -> Set[str]:
    names: Set[str] = set()
    for entry in node["in"]:
        default = entry.get("default")
        if isinstance(default, dict):
            names.update([default["property"]] if "property" in default else default.get("properties", []))
    return names


def _node_findings(
    node_id: str,
    node: Dict[str, Any],
    rule: Dict[str, Any],
    findings: Dict[Tuple[str, str, str, str], List[str]],
    details: Dict[Tuple[str, str, str, str], str],
    classes: Dict[str, Any],
) -> None:
    node_type = node["class"]

    def add(code: str, detail: str, message_detail: str = "") -> None:
        key = (_SEVERITY_OF_CODE.get(code, "error"), code, node_type, detail)
        findings[key].append(node_id)
        details.setdefault(key, message_detail or detail)

    if rule["kind"] == "unsupported":
        add("unsupported-live", "", rule["reason"])
    for item in node.get("unserialized", []):
        add("unserialized-live", item["property"], item["property"])
    for entry in node["in"]:
        if entry.get("implicit") and entry["pin"] not in rule.get("pins", {}):
            add("unresolved-implicit-default", entry["pin"])
    if "consumes" in rule:
        accounted = set(rule["consumes"]) | set(rule.get("ignores", [])) | _default_properties(node)
        for name in sorted(set(node["props"]) - accounted):
            add("unruled-prop" if rule.get("generic") else "unconsumed-prop", name)
    for name, allowed in rule.get("supportedValues", {}).items():
        value = node["props"].get(name, classes.get(node_type, {}).get(name))
        if value is not None and value not in allowed:
            add("unsupported-value-live", f"{name} = {value}")
    if rule.get("generic"):
        add("generic-node", "")


def _as_diagnostics(
    label: str,
    findings: Dict[Tuple[str, str, str, str], List[str]],
    details: Dict[Tuple[str, str, str, str], str],
) -> List[Diagnostic]:
    diagnostics = []
    for key, node_ids in sorted(findings.items()):
        severity, code, node_type, detail = key
        message = _MESSAGES[code].format(type=node_type, detail=details[key])
        diagnostics.append(Diagnostic(severity, code, message, label, node_type, detail, sorted(node_ids)))
    return diagnostics


def audit(export: Export, rulebook: Rulebook) -> Dict[str, Any]:
    diagnostics = validate(export)
    types: Dict[str, Dict[str, Any]] = {}
    graph_summaries: Dict[str, Dict[str, int]] = {}
    manifest = export.manifest
    known_textures = set(manifest.get("textures", {}))

    for label, graph in export.graphs.items():
        data = graph.data
        live = live_nodes(data, rulebook)
        graph_summaries[label] = {"nodes": len(data["nodes"]), "live": len(live)}
        findings: Dict[Tuple[str, str, str, str], List[str]] = defaultdict(list)
        details: Dict[Tuple[str, str, str, str], str] = {}

        for node_id, node in sorted(data["nodes"].items()):
            if node_id in live:
                for node_type, pin in _unsupported_attribute_uses(data["nodes"], node, rulebook):
                    key = ("error", "unsupported-attribute-live", node_type, pin)
                    findings[key].append(node_id)
                    details.setdefault(key, pin)

        for node_id in sorted(data["nodes"]):
            node = data["nodes"][node_id]
            node_type = node["class"]
            is_live = node_id in live
            rule = rulebook.resolve(node_type)
            kind = "unknown" if rule is None else "generic" if rule.get("generic") else rule["kind"]
            entry = types.setdefault(node_type, {"type": node_type, "kind": kind, "count": 0, "live": 0})
            entry["count"] += 1
            entry["live"] += int(is_live)
            if rule is None:
                key = ("error" if is_live else "warn", "unknown-node-live" if is_live else "unknown-node-dead",
                       node_type, "")
                findings[key].append(node_id)
                details.setdefault(key, "")
                continue
            if not is_live:
                continue
            _node_findings(node_id, node, rule, findings, details, data.get("classes", {}))
            texture = node["props"].get("Texture")
            if isinstance(texture, str) and texture.startswith("/") and texture not in known_textures:
                key = ("warn", "texture-meta-missing", node_type, texture)
                findings[key].append(node_id)
                details.setdefault(key, texture)

        diagnostics.extend(_as_diagnostics(label, findings, details))
        approximate = [group["comment"] for group in data.get("groups", []) if group.get("source") == "anchorContainment"]
        if approximate:
            diagnostics.append(Diagnostic(
                "warn", "group-approx",
                f"{len(approximate)} comment group(s) were assigned by node anchor only, so membership is approximate.",
                label))

    if not manifest.get("valueTypes", {}).get("available"):
        reason = manifest.get("valueTypes", {}).get("error", "not collected")
        diagnostics.append(Diagnostic("warn", "valuetype-missing", f"Resolved connection types are unavailable: {reason}"))
    hlsl_error = manifest.get("hlsl", {}).get("error")
    if hlsl_error or "hlsl" not in manifest:
        diagnostics.append(Diagnostic("warn", "hlsl-missing", f"Compiled HLSL is unavailable: {hlsl_error or 'not collected'}"))
    for function_path, class_name in sorted(manifest.get("functionClasses", {}).items()):
        if class_name.endswith("Instance"):
            diagnostics.append(Diagnostic(
                "warn", "function-instance",
                f"{function_path} is a {class_name}; its parameter overrides are not captured.", function_path))

    diagnostics.sort(key=lambda item: (_SEVERITY_ORDER[item.severity], item.code, item.graph, item.type, item.detail))
    counts = {severity: sum(item.severity == severity for item in diagnostics) for severity in _SEVERITY_ORDER}
    return {
        "owner": manifest.get("owner", ""),
        "graphs": graph_summaries,
        "types": sorted(types.values(), key=lambda entry: (-entry["count"], entry["type"])),
        "counts": counts,
        "diagnostics": [item.as_json() for item in diagnostics],
        "valid": counts["error"] == 0,
    }


def lint_rules(exports: Iterable[Export], rulebook: Rulebook) -> Dict[str, Any]:
    seen_pins: Dict[str, Set[str]] = defaultdict(set)
    seen_pin_labels: Dict[str, Set[str]] = defaultdict(set)
    seen_props: Dict[str, Set[str]] = defaultdict(set)
    seen_types: Dict[str, int] = defaultdict(int)
    class_properties: Dict[str, Set[str]] = defaultdict(set)
    for export in exports:
        for graph in export.graphs.values():
            for node_type, defaults in graph.data.get("classes", {}).items():
                class_properties[node_type].update(defaults)
            for node in graph.nodes.values():
                node_type = node["class"]
                seen_types[node_type] += 1
                seen_pins[node_type].update(entry["pin"] for entry in node["in"])
                seen_pin_labels[node_type].update(entry["label"] for entry in node["in"] if entry.get("label"))
                seen_props[node_type].update(node["props"])

    unruled = sorted(node_type for node_type in seen_types if rulebook.get(node_type) is None)
    problems: List[str] = []
    unseen_pins: List[str] = []
    for node_type in rulebook.types():
        rule = rulebook.get(node_type)
        if node_type.endswith("*") or node_type not in seen_types:
            continue
        pins = seen_pins[node_type]
        known_props = seen_props[node_type] | class_properties[node_type]
        for pin in rule.get("pins", {}):
            if pin not in pins:
                unseen_pins.append(f"{node_type}.{pin}")
        for field_name in ("cond", "true", "false", "pick"):
            pin = rule.get(field_name)
            if isinstance(pin, str) and pin not in pins:
                problems.append(f"{node_type}: {field_name} pin {pin!r} matches no pin on any instance")
        for pin in rule.get("prefer", []):
            if pin not in pins and pin not in seen_pin_labels[node_type]:
                problems.append(f"{node_type}: prefer pin {pin!r} matches no pin on any instance")
        for pin, pin_rule in rule.get("pins", {}).items():
            if "prop" in pin_rule and pin_rule["prop"] not in known_props:
                problems.append(f"{node_type}.{pin}: property {pin_rule['prop']!r} is not a known property")
        for name in rule.get("consumes", []):
            if name not in known_props:
                problems.append(f"{node_type}: consumes {name!r}, which is not a known property")
    unseen = sorted(node_type for node_type in rulebook.types() if not node_type.endswith("*") and node_type not in seen_types)
    return {"unruled": unruled, "problems": problems, "unseen": unseen, "unseenPins": sorted(unseen_pins),
            "typeCounts": dict(sorted(seen_types.items()))}
