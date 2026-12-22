"""Readable dependency trees of a raw export graph, with implicit pin values, switches and function defaults resolved."""

from __future__ import annotations

import json
import re
from typing import Any, Dict, List, Optional, Set, Tuple

from graph_ir import MATERIAL_LABEL, Export, active_outputs, asset_file_stem
from params import node_prop, sanitize_parameter_name
from rules import Rulebook, chosen_pin

_SHOWN_ELSEWHERE = {"NodeColor", "bLastPreviewed", "ParameterName", "Group", "SortPriority", "DefaultValue",
                    "Texture", "SamplerType", "SamplerSource", "Code", "Declaration", "Name", "MaterialFunction",
                    "InputName", "InputType", "Description", "PreviewValue", "bUsePreviewValueAsDefault", "OutputName",
                    "ExternalCodeIdentifiers"}
_CALL_LABEL_SUFFIX = re.compile(r"^(.*) \([A-Za-z0-9]+\)$")


class TraceError(Exception):
    pass


def function_name(export: Export, path: str) -> str:
    """The function's file stem, or its full asset path when another function of the export has the same stem."""
    stem = asset_file_stem(path)
    clashes = [label for label in export.graphs if label != MATERIAL_LABEL and asset_file_stem(label) == stem]
    return path if len(clashes) > 1 else stem


def resolve_graph(export: Export, name: str) -> str:
    if name in export.graphs:
        return name
    matches = [label for label in export.graphs if label != MATERIAL_LABEL and asset_file_stem(label) == name]
    if len(matches) == 1:
        return matches[0]
    if matches:
        raise TraceError(f"{name!r} is ambiguous; use the full asset path: {', '.join(sorted(matches))}")
    available = [MATERIAL_LABEL] + [function_name(export, label) for label in export.graphs if label != MATERIAL_LABEL]
    raise TraceError(f"No graph {name!r}; available: {', '.join(available)}")


def _compact(value: Any, limit: int = 140) -> str:
    text = json.dumps(value, ensure_ascii=False, separators=(",", ":"))
    return text if len(text) <= limit else text[: limit - 3] + "..."


class Tracer:
    def __init__(self, export: Export, rulebook: Rulebook, graph_label: str,
                 overrides: Optional[Dict[str, bool]] = None, fold_defaults: bool = False) -> None:
        self.export = export
        self.rulebook = rulebook
        self.label = graph_label
        self.graph = export.graphs[graph_label].data
        self.nodes = self.graph["nodes"]
        self.overrides = overrides or {}
        self.fold_defaults = fold_defaults
        self.seen: Set[str] = set()
        self.group_context: Tuple[str, ...] = ()
        self.group_of: Dict[str, List[str]] = {}
        for group in self.graph.get("groups", []):
            for node_id in group["nodes"]:
                self.group_of.setdefault(node_id, []).append(group["comment"].replace("\n", " ").strip())

    def targets(self) -> List[str]:
        names = list(active_outputs(self.graph))
        for _, node in sorted(self.nodes.items()):
            if node["class"] == "FunctionOutput":
                names.append(str(self._prop(node, "OutputName")))
        return names

    def trace(self, target: str) -> List[str]:
        self.seen = set()
        self.group_context = ()
        lines: List[str] = []
        outputs = active_outputs(self.graph)
        if target in outputs:
            endpoint = outputs[target]
            self._emit(lines, "", f"[{target}] <- {self._source(endpoint['from'], endpoint.get('swizzle', ''), '')}",
                       endpoint["from"][0])
            return lines
        for node_id, node in sorted(self.nodes.items()):
            if node["class"] == "FunctionOutput" and str(self._prop(node, "OutputName")) == target:
                self._emit(lines, "", f"[{target}] <- {node_id}", node_id)
                return lines
        if target in self.nodes:
            self._emit(lines, "", f"[{target}] <- {target}", target)
            return lines
        raise TraceError(f"{target!r} is neither an output, a function output nor a node id of {self.label}; "
                         f"outputs: {', '.join(self.targets()) or '-'}")

    def _prop(self, node: Dict[str, Any], key: str) -> Any:
        return node_prop(self.graph, node, key)

    def _rule(self, node: Dict[str, Any]) -> Dict[str, Any]:
        return self.rulebook.get(node["class"]) or {}

    def _source(self, source: List[Any], swizzle: str, value_type: str) -> str:
        node_id, pin = source
        outputs = self.nodes[node_id]["out"]
        text = node_id
        if len(outputs) > 1:
            name = outputs[pin] if isinstance(pin, int) else pin
            text += "." + (name or f"#{pin}")
        if swizzle:
            text += f" .{swizzle}"
        if value_type:
            text += f" [{value_type}]"
        return text

    def _describe(self, node_id: str) -> str:
        text = self._head(node_id)
        comment = self.nodes[node_id].get("comment")
        if comment:
            text += "  // " + " / ".join(comment.replace("\r", "").split("\n"))
        return text

    def _head(self, node_id: str) -> str:
        node = self.nodes[node_id]
        rule = self._rule(node)
        parts = [node["class"]]
        param_type = rule.get("paramType")
        if param_type:
            parts.append(f'"{self._prop(node, "ParameterName")}"')
            if param_type == "texture2d":
                parts.append(f"texture={self._texture_name(self._prop(node, 'Texture'))}")
            else:
                parts.append(f"default={_compact(self._prop(node, 'DefaultValue'))}")
            group = self._prop(node, "Group")
            if group not in (None, "None"):
                parts.append(f'group="{group}"')
        elif rule.get("kind") == "texture":
            parts.append(f"texture={self._texture_name(self._prop(node, 'Texture'))}")
        if rule.get("kind") == "texture":
            sampler = self._prop(node, "SamplerType")
            if sampler and sampler != "SAMPLERTYPE_Color":
                parts.append(f"sampler={str(sampler).replace('SAMPLERTYPE_', '')}")
        if node["class"] == "NamedRerouteDeclaration":
            parts.append(f'"{self._prop(node, "Name")}"')
        if node["class"] == "FunctionInput":
            parts.append(f'"{self._prop(node, "InputName")}" ({str(self._prop(node, "InputType")).replace("FunctionInput_", "")})')
            if self._prop(node, "bUsePreviewValueAsDefault"):
                parts.append("has default")
        if node["class"] == "FunctionOutput":
            parts.append(f'"{self._prop(node, "OutputName")}"')
        if node["class"] == "NamedRerouteUsage":
            declaration = node["props"].get("Declaration", {}).get("ref")
            if declaration in self.nodes:
                parts.append(f'"{self._prop(self.nodes[declaration], "Name")}"')
        if node["class"] == "MaterialFunctionCall":
            path = node["props"].get("MaterialFunction", "")
            parts.append(f"function={function_name(self.export, path)}")
            parts.append("outputs=" + ",".join(name or f"#{i}" for i, name in enumerate(node["out"])))
        extra = self._shown_props(node)
        if extra:
            parts.append(_compact(extra))
        return " ".join(parts)

    def _shown_props(self, node: Dict[str, Any]) -> Dict[str, Any]:
        return {key: value for key, value in node["props"].items() if key not in _SHOWN_ELSEWHERE}

    @staticmethod
    def _texture_name(path: Any) -> str:
        return asset_file_stem(path) if isinstance(path, str) and path else "-"

    def _emit(self, lines: List[str], indent: str, prefix: str, node_id: str) -> None:
        if node_id in self.seen:
            lines.append(f"{indent}{prefix} (above)")
            return
        self.seen.add(node_id)
        node = self.nodes[node_id]
        own_groups = tuple(self.group_of.get(node_id, ()))
        text = self._describe(node_id)
        if own_groups and own_groups != self.group_context:
            text += "  [in " + "; ".join(f'"{name}"' for name in own_groups) + "]"
        lines.append(f"{indent}{prefix} : {text}")
        enclosing, self.group_context = self.group_context, own_groups
        try:
            self._expand(lines, indent + "  ", node)
        finally:
            self.group_context = enclosing

    def _expand(self, lines: List[str], child_indent: str, node: Dict[str, Any]) -> None:
        if node["class"] == "Custom":
            for code_line in str(self._prop(node, "Code")).splitlines():
                lines.append(f"{child_indent}| {code_line}")
        rule = self._rule(node)
        if rule.get("kind") == "select":
            self._select(lines, child_indent, node, rule)
            return
        if rule.get("kind") == "choose":
            self._choose(lines, child_indent, node, rule)
            return
        if node["class"] == "NamedRerouteUsage":
            declaration = node["props"].get("Declaration", {}).get("ref")
            if declaration in self.nodes:
                self._emit(lines, child_indent, f"(declaration) <- {declaration}", declaration)
            return
        if node["class"] == "MaterialFunctionCall":
            lines.append(f"{child_indent}(function body: trace --graph {function_name(self.export, node['props'].get('MaterialFunction', ''))})")
        for entry in node["in"]:
            self._pin(lines, child_indent, node, entry)

    def _pin(self, lines: List[str], indent: str, node: Dict[str, Any], entry: Dict[str, Any]) -> None:
        label = entry["pin"] + (f"({entry['label']})" if entry.get("label") and entry["label"] != entry["pin"] else "")
        if "from" in entry:
            source = self._source(entry["from"], entry.get("swizzle", ""), entry.get("vt", ""))
            self._emit(lines, indent, f"{label} <- {source}", entry["from"][0])
        else:
            lines.append(f"{indent}{label} = {self._unconnected(node, entry)}")

    def _unconnected(self, node: Dict[str, Any], entry: Dict[str, Any]) -> str:
        pin_rule = self._rule(node).get("pins", {}).get(entry["pin"], {})
        if "default" in entry:
            default = entry["default"]
            value = default["value"]
            prop = default.get("property") or ",".join(default.get("properties", []))
            if pin_rule.get("builtin") and pin_rule.get("index") == "$default":
                return f"{pin_rule['builtin']}[{value}]  (property {prop})"
            return f"{_compact(value)}  (property {prop})"
        if entry.get("implicit"):
            if "builtin" in pin_rule:
                index = pin_rule.get("index")
                return f"builtin {pin_rule['builtin']}" + (f"[{index}]" if index is not None else "")
            if "prop" in pin_rule:
                value = self._prop(node, pin_rule["prop"])
                shown = asset_file_stem(value) if isinstance(value, str) and value.startswith("/") else _compact(value)
                return f"property {pin_rule['prop']} = {shown}"
            if "pin" in pin_rule:
                return f"same as pin {pin_rule['pin']}"
            if pin_rule.get("ignored"):
                return "ignored when unconnected"
            return "implicit built-in value (no rule: run mgx audit)"
        if node["class"] == "MaterialFunctionCall":
            return self._callee_default(node, entry)
        return "unconnected"

    def _callee_default(self, node: Dict[str, Any], entry: Dict[str, Any]) -> str:
        match = _CALL_LABEL_SUFFIX.match(entry["pin"])
        input_name = match.group(1) if match else entry["pin"]
        callee = self.export.graphs.get(node["props"].get("MaterialFunction", ""))
        if callee is None:
            return "unconnected (function not exported)"
        data = callee.data
        for function_input in data["nodes"].values():
            if function_input["class"] != "FunctionInput" or str(node_prop(data, function_input, "InputName")) != input_name:
                continue
            if not node_prop(data, function_input, "bUsePreviewValueAsDefault"):
                return f"unconnected; the function requires input {input_name!r}"
            preview = next((e for e in function_input["in"] if e["pin"] == "Preview"), None)
            if preview and "from" in preview:
                source_id = preview["from"][0]
                source = data["nodes"][source_id]
                return f"function default: {source_id} ({source['class']}) feeds the input's Preview"
            if preview and "default" in preview:
                return f"function default: {_compact(preview['default']['value'])}"
            return "function default (preview value unavailable)"
        return f"unconnected; no input {input_name!r} in the function"

    def _override(self, name: str) -> Optional[bool]:
        for key in (name, sanitize_parameter_name(name)):
            if key in self.overrides:
                return self.overrides[key]
        return None

    def _static_bool(self, node_id: str) -> Tuple[Optional[bool], str]:
        node = self.nodes[node_id]
        rule = self._rule(node)
        if rule.get("paramType") == "bool":
            name = str(self._prop(node, "ParameterName"))
            default = bool(self._prop(node, "DefaultValue"))
            override = self._override(name)
            if override is not None:
                return override, f'parameter "{name}" = {override} (--set)'
            return (default if self.fold_defaults else None), f'parameter "{name}" (default {default})'
        if node["class"] == "StaticBool":
            return bool(self._prop(node, "Value")), "constant"
        if node["class"] == "FunctionInput":
            name = str(self._prop(node, "InputName"))
            override = self._override(name)
            if override is not None:
                return override, f'function input "{name}" = {override} (--set)'
            preview = next((entry for entry in node["in"] if entry["pin"] == "Preview"), None)
            if self.fold_defaults and preview and "from" in preview and self._prop(node, "bUsePreviewValueAsDefault"):
                value, _ = self._static_bool(preview["from"][0])
                if value is not None:
                    return value, f'function input "{name}", its default {value}'
            return None, f'function input "{name}", decided at each call site'
        return None, f"{node['class']} {node_id}, decided where the graph is used"

    def _choose(self, lines: List[str], indent: str, node: Dict[str, Any], rule: Dict[str, Any]) -> None:
        entries = {entry["pin"]: entry for entry in node["in"]}
        pin = chosen_pin(node, rule)
        lines.append(f"{indent}choose: {pin} (the engine takes the first connected of {', '.join(rule['prefer'])}); "
                     f"the other inputs are not shown")
        if pin in entries:
            self._pin(lines, indent, node, entries[pin])

    def _select_state(
        self, node: Dict[str, Any], rule: Dict[str, Any],
    ) -> Tuple[Optional[bool], str, Optional[Dict[str, Any]], Dict[str, Dict[str, Any]]]:
        """(folded value or None, note, selector entry, entries by pin) of a static switch."""
        entries = {entry["pin"]: entry for entry in node["in"]}
        selector_entry: Optional[Dict[str, Any]] = None
        if rule.get("param"):
            name = str(self._prop(node, "ParameterName"))
            default = bool(self._prop(node, "DefaultValue"))
            override = self._override(name)
            value = override if override is not None else (default if self.fold_defaults else None)
            note = f'parameter "{name}" = {override} (--set)' if override is not None else f'parameter "{name}" (default {default})'
        else:
            selector_entry = entries.get(rule["cond"])
            if selector_entry and "from" in selector_entry:
                value, note = self._static_bool(selector_entry["from"][0])
            else:
                default = bool(selector_entry["default"]["value"]) if selector_entry and "default" in selector_entry else False
                value = default if self.fold_defaults else None
                note = f"unconnected selector, default {default}"
        return value, note, selector_entry, entries

    def _select(self, lines: List[str], indent: str, node: Dict[str, Any], rule: Dict[str, Any]) -> None:
        value, note, selector_entry, entries = self._select_state(node, rule)
        lines.append(f"{indent}select: {note}")

        if value is None:
            if selector_entry is not None:
                self._pin(lines, indent, node, selector_entry)
            for pin in (rule["true"], rule["false"]):
                self._pin(lines, indent, node, entries[pin])
            return
        chosen = rule["true"] if value else rule["false"]
        lines.append(f"{indent}[folded to the {'True' if value else 'False'} branch; the other branch is not shown]")
        self._pin(lines, indent, node, entries[chosen])
