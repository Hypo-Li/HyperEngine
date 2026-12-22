"""Load and validate the declarative node-rule catalogue."""

from __future__ import annotations

import json
import os
import re
from typing import Any, Dict, List, Optional

RULES_VERSION = 2
KINDS = ("expr", "builtin", "literal", "param", "texture", "select", "pick", "choose", "call", "custom",
         "alias", "io", "output", "unsupported")
_PIN_RULE_KEYS = ("builtin", "index", "prop", "pin", "ignored")
_PIN_RULE_SOURCES = ("builtin", "prop", "pin", "ignored")
_STRUCTURAL = re.compile(r"(Parameter|Switch|Interpolator|MaterialAttributes)$|^ShadingModel$")
GENERIC_RULE: Dict[str, Any] = {"kind": "expr", "generic": True, "consumes": []}


def chosen_pin(node: Dict[str, Any], rule: Dict[str, Any]) -> str:
    """The input a `choose` node resolves to: the first pin of `prefer` that is connected, else the last one."""
    for preferred in rule["prefer"]:
        for entry in node["in"]:
            if "from" in entry and (entry["pin"] == preferred or entry.get("label") == preferred):
                return entry["pin"]
    return rule["prefer"][-1]


class Rulebook:
    def __init__(self, nodes: Dict[str, Dict[str, Any]]) -> None:
        self._raw = nodes
        errors = self._validate()
        if errors:
            raise ValueError("Invalid node rules:\n  " + "\n  ".join(errors))
        self._resolved = {name: self._resolve(name) for name in nodes}
        self._wildcards = sorted((name[:-1] for name in nodes if name.endswith("*")), key=len, reverse=True)

    @classmethod
    def load(cls, path: str) -> "Rulebook":
        with open(path, encoding="utf-8") as handle:
            data = json.load(handle)
        if data.get("version") != RULES_VERSION or not isinstance(data.get("nodes"), dict):
            raise ValueError(f"{path} is not a version {RULES_VERSION} node rule file.")
        return cls(data["nodes"])

    @classmethod
    def load_default(cls) -> "Rulebook":
        return cls.load(os.path.join(os.path.dirname(__file__), "rules", "nodes.json"))

    def get(self, node_type: str) -> Optional[Dict[str, Any]]:
        rule = self._resolved.get(node_type)
        if rule is not None:
            return rule
        for prefix in self._wildcards:
            if node_type.startswith(prefix):
                return self._resolved[prefix + "*"]
        return None

    def resolve(self, node_type: str) -> Optional[Dict[str, Any]]:
        """The rule for a node type, or the generic expression rule for a type that is plain math by its name."""
        rule = self.get(node_type)
        if rule is not None:
            return rule
        if "." in node_type or _STRUCTURAL.search(node_type):
            return None
        return GENERIC_RULE

    def types(self) -> List[str]:
        return sorted(self._raw)

    def _validate(self) -> List[str]:
        errors: List[str] = []
        for name, rule in sorted(self._raw.items()):
            kind = rule.get("kind")
            parent = rule.get("extends")
            if parent is not None and parent not in self._raw:
                errors.append(f"{name}: extends unknown rule {parent!r}")
            if kind is None and parent is None:
                errors.append(f"{name}: missing kind")
            if kind is not None and kind not in KINDS:
                errors.append(f"{name}: unknown kind {kind!r}")
            if kind == "unsupported" and not rule.get("reason"):
                errors.append(f"{name}: unsupported rules need a reason")
            if kind == "select":
                if not rule.get("true") or not rule.get("false"):
                    errors.append(f"{name}: select rules need true and false pins")
                if bool(rule.get("cond")) == bool(rule.get("param")):
                    errors.append(f"{name}: select rules need exactly one of cond and param")
            if rule.get("paramType") not in (None, "float", "vector", "bool", "texture2d", "font"):
                errors.append(f"{name}: unknown paramType {rule['paramType']!r}")
            if kind == "pick" and not rule.get("pick"):
                errors.append(f"{name}: pick rules need a pick pin")
            supported = rule.get("supportedValues", {})
            if not isinstance(supported, dict) or not all(isinstance(values, list) and values for values in supported.values()):
                errors.append(f"{name}: supportedValues must map a property to a non-empty list of values")
            if kind == "choose" and not (isinstance(rule.get("prefer"), list) and rule["prefer"]):
                errors.append(f"{name}: choose rules need a non-empty prefer list of pins")
            for pin, pin_rule in rule.get("pins", {}).items():
                if not isinstance(pin_rule, dict) or set(pin_rule) - set(_PIN_RULE_KEYS) \
                        or sum(key in pin_rule for key in _PIN_RULE_SOURCES) != 1:
                    errors.append(f"{name}.{pin}: pin rule needs exactly one of {_PIN_RULE_SOURCES}")
        for name in self._raw:
            seen = set()
            current = name
            while current is not None and current in self._raw:
                if current in seen:
                    errors.append(f"{name}: extends cycle")
                    break
                seen.add(current)
                current = self._raw[current].get("extends")
        return errors

    def _resolve(self, name: str) -> Dict[str, Any]:
        rule = dict(self._raw[name])
        parent_name = rule.pop("extends", None)
        if parent_name is None:
            return rule
        parent = self._resolve(parent_name)
        merged = {**parent, **rule}
        merged["pins"] = {**parent.get("pins", {}), **rule.get("pins", {})}
        return merged
