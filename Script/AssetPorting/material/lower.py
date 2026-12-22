"""Flat, ordered text of what each output computes: one line per node, and a line reads only lines above it."""

from __future__ import annotations

import os
from typing import Any, Dict, List, Optional, Set, Tuple

from graph_ir import MATERIAL_LABEL, Export, active_outputs, iter_refs, unique_stems
from library import live_functions
from rules import Rulebook, chosen_pin
from trace import _SHOWN_ELSEWHERE, Tracer, TraceError, function_name

LOWERED_DIRECTORY = "lowered"


class Lowerer(Tracer):
    """The same resolution as `trace` (implicit pins, callee defaults, switches), laid out as a list instead of a tree."""

    def lower(self, targets: Optional[List[str]] = None) -> List[str]:
        self.defined: Set[str] = set()
        self.group_context = ()
        lines = [f"# {self._title()}",
                 "# one line per node, named by its id in the JSON; a line reads only lines above it; "
                 "references are <id>[.output] [.swizzle] [value type]"]
        folded = [f"{name}={value}" for name, value in sorted(self.overrides.items())]
        if self.fold_defaults:
            folded.append("every other switch at its default")
        if folded:
            lines.append("# static switches folded: " + ", ".join(folded))
        for target in targets or self.targets():
            root, closing = self._root(target)
            lines.append("")
            lines.append(f"# {target}")
            lines.extend(line for node_id in self._order(root) for line in self._lines(node_id))
            if closing:
                lines.append(closing)
        return lines

    def _title(self) -> str:
        if self.label == MATERIAL_LABEL:
            return f"{self.export.manifest.get('owner', MATERIAL_LABEL)} (material)"
        return f"{function_name(self.export, self.label)} ({self.label})"

    def _root(self, target: str) -> Tuple[str, str]:
        outputs = active_outputs(self.graph)
        if target in outputs:
            endpoint = outputs[target]
            return endpoint["from"][0], f"[{target}] = {self._source(endpoint['from'], endpoint.get('swizzle', ''), '')}"
        for node_id, node in sorted(self.nodes.items()):
            if node["class"] == "FunctionOutput" and str(self._prop(node, "OutputName")) == target:
                return node_id, ""
        if target in self.nodes:
            return target, ""
        raise TraceError(f"{target!r} is neither an output, a function output nor a node id of {self.label}; "
                         f"outputs: {', '.join(self.targets()) or '-'}")

    def _shown_props(self, node: Dict[str, Any]) -> Dict[str, Any]:
        """The changed properties, plus the effective value of everything the rule says the node's meaning depends on."""
        rule = self._rule(node)
        names = list(rule.get("consumes", []))
        if "consumes" not in rule and rule.get("kind") in ("literal", "builtin"):
            names = [name for name in self.graph.get("classes", {}).get(node["class"], {}) if name not in _SHOWN_ELSEWHERE]
        effective = {name: self._prop(node, name) for name in names if self._prop(node, name) is not None}
        shown = {**effective, **super()._shown_props(node)}
        if node["class"] == "Custom":
            shown.pop("Inputs", None)
        for entry in node["in"]:
            default = entry.get("default")
            if isinstance(default, dict):
                for name in [default["property"]] if "property" in default else default.get("properties", []):
                    shown.pop(name, None)
        return shown

    def _followed(self, node_id: str) -> List[str]:
        node = self.nodes[node_id]
        rule = self._rule(node)
        entries = node["in"]
        if rule.get("kind") == "choose":
            pin = chosen_pin(node, rule)
            entries = [entry for entry in entries if entry["pin"] == pin]
        elif rule.get("kind") == "select":
            value, _, _, _ = self._select_state(node, rule)
            if value is not None:
                chosen = rule["true"] if value else rule["false"]
                entries = [entry for entry in entries if entry["pin"] == chosen]
        return [entry["from"][0] for entry in entries if "from" in entry] + list(iter_refs(node["props"]))

    def _order(self, root: str) -> List[str]:
        """The nodes root needs that no earlier target defined, each after everything it reads."""
        order: List[str] = []
        seen = set(self.defined)
        if root in seen:
            return order
        seen.add(root)
        stack = [(root, iter(self._followed(root)))]
        while stack:
            node_id, children = stack[-1]
            for child in children:
                if child in self.nodes and child not in seen:
                    seen.add(child)
                    stack.append((child, iter(self._followed(child))))
                    break
            else:
                order.append(node_id)
                stack.pop()
        self.defined.update(order)
        return order

    def _lines(self, node_id: str) -> List[str]:
        node = self.nodes[node_id]
        text = f"{node_id} = {self._head(node_id)}{self._body(node)}"
        own_groups = tuple(self.group_of.get(node_id, ()))
        if own_groups and own_groups != self.group_context:
            text += "  [in " + "; ".join(f'"{name}"' for name in own_groups) + "]"
        self.group_context = own_groups
        if node.get("comment"):
            text += "  // " + " / ".join(node["comment"].replace("\r", "").split("\n"))
        lines = [text]
        if node["class"] == "Custom":
            lines.extend(f"    | {code_line}" for code_line in str(self._prop(node, "Code")).splitlines())
        return lines

    def _body(self, node: Dict[str, Any]) -> str:
        rule = self._rule(node)
        entries = {entry["pin"]: entry for entry in node["in"]}
        if rule.get("kind") == "choose":
            pin = chosen_pin(node, rule)
            source = self._entry_text(node, entries[pin]) if pin in entries else "unconnected"
            return f" choose {pin} (the first connected of {', '.join(rule['prefer'])}) -> {source}"
        if rule.get("kind") == "select":
            value, note, _, _ = self._select_state(node, rule)
            if value is not None:
                chosen = rule["true"] if value else rule["false"]
                return f" folded to the {'True' if value else 'False'} branch [{note}] -> {self._entry_text(node, entries[chosen])}"
        parts: List[str] = []
        if node["class"] == "NamedRerouteUsage":
            declaration = node["props"].get("Declaration", {}).get("ref")
            if declaration in self.nodes:
                parts.append(f"declaration={declaration}")
        for entry in node["in"]:
            text = self._entry_text(node, entry)
            if text == "unconnected" and node["class"] != "MaterialFunctionCall":
                continue
            parts.append(f"{self._pin_label(entry)}={text}")
        return f"({', '.join(parts)})" if parts else ""

    @staticmethod
    def _pin_label(entry: Dict[str, Any]) -> str:
        return entry["pin"] + (f"({entry['label']})" if entry.get("label") and entry["label"] != entry["pin"] else "")

    def _entry_text(self, node: Dict[str, Any], entry: Dict[str, Any]) -> str:
        if "from" in entry:
            return self._source(entry["from"], entry.get("swizzle", ""), entry.get("vt", ""))
        return self._unconnected(node, entry)


def lower_graph(
    export: Export,
    rulebook: Rulebook,
    label: str,
    targets: Optional[List[str]] = None,
    overrides: Optional[Dict[str, bool]] = None,
    fold_defaults: bool = False,
) -> List[str]:
    return Lowerer(export, rulebook, label, overrides, fold_defaults).lower(targets)


def lower_export(
    export: Export,
    rulebook: Rulebook,
    directory: str,
    overrides: Optional[Dict[str, bool]] = None,
    fold_defaults: bool = False,
) -> List[Tuple[str, int]]:
    """Write Material.txt and Functions/<name>.txt for every function the material really calls; return (file, lines)."""
    stems = unique_stems([label for label in export.graphs if label != MATERIAL_LABEL])
    files = [(MATERIAL_LABEL, "Material.txt")] + [(path, f"Functions/{stems[path]}.txt") for path in live_functions(export, rulebook)]

    for stale in ["Material.txt"] + [os.path.join("Functions", name) for name in _text_files(os.path.join(directory, "Functions"))]:
        if os.path.isfile(os.path.join(directory, stale)):
            os.remove(os.path.join(directory, stale))
    written: List[Tuple[str, int]] = []
    for label, relative in files:
        lines = lower_graph(export, rulebook, label, None, overrides, fold_defaults)
        path = os.path.join(directory, *relative.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as handle:
            handle.write("\n".join(lines) + "\n")
        written.append((relative, len(lines)))
    return written


def _text_files(directory: str) -> List[str]:
    return [name for name in os.listdir(directory) if name.endswith(".txt")] if os.path.isdir(directory) else []
