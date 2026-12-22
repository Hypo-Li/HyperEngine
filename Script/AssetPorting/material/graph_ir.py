"""Raw graph IR: build from the native bridge dump, write/load an export directory, validate."""

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
from dataclasses import dataclass, field
from typing import Any, Callable, Dict, Iterable, Iterator, List, Optional, Set, Tuple

RAW_FORMAT = "ue-material-raw"
MANIFEST_FORMAT = "ue-material-raw-manifest"
RAW_VERSION = 4
LEGACY_RAW_DIRECTORY = "raw"
MANIFEST_FILE = "manifest.json"
MATERIAL_FILE = "Material.json"
MATERIAL_LABEL = "Material"
FUNCTIONS_DIRECTORY = "Functions"
INSTANCES_DIRECTORY = "Instances"
TEXTURES_DIRECTORY = "Textures"
HLSL_STAGES = ("pixel", "vertex", "uniforms")

FUNCTION_CALL_TYPE = "MaterialFunctionCall"
FUNCTION_PROPERTY = "MaterialFunction"
NAMED_REROUTE_USAGE_TYPE = "NamedRerouteUsage"
NAMED_REROUTE_DECLARATION_TYPE = "NamedRerouteDeclaration"

_EXPRESSION_PREFIX = "MaterialExpression"


@dataclass
class Diagnostic:
    severity: str
    code: str
    message: str
    graph: str = ""
    type: str = ""
    detail: str = ""
    nodes: List[str] = field(default_factory=list)

    def as_json(self) -> Dict[str, Any]:
        value: Dict[str, Any] = {"severity": self.severity, "code": self.code, "message": self.message}
        for key in ("graph", "type", "detail"):
            if getattr(self, key):
                value[key] = getattr(self, key)
        if self.nodes:
            value["nodes"] = self.nodes
        return value


def node_type(class_path: Any) -> str:
    module, _, name = str(class_path).rpartition(".")
    short = name[len(_EXPRESSION_PREFIX):] if name.startswith(_EXPRESSION_PREFIX) else name
    module_name = module.rsplit("/", 1)[-1]
    return short if module_name in ("", "Engine") else f"{module_name}.{short}"


def _output_names(expression: Dict[str, Any]) -> List[str]:
    outputs = sorted(expression.get("outputs", []), key=lambda output: int(output.get("index", 0)))
    return ["" if str(output.get("name", "")) in ("", "None") else str(output["name"]) for output in outputs]


def _pin_ref(names: List[str], name: Any, index: Any) -> Any:
    return name if name and names.count(name) == 1 else int(index)


def _rewrite_refs(value: Any, ids: Dict[str, str]) -> Any:
    if isinstance(value, str):
        return {"ref": ids[value]} if value in ids else value
    if isinstance(value, list):
        return [_rewrite_refs(item, ids) for item in value]
    if isinstance(value, dict):
        return {key: _rewrite_refs(item, ids) for key, item in value.items()}
    return value


def _value_type_index(value_types: Optional[Dict[str, Any]]) -> Dict[Tuple[str, int, str, int], str]:
    seen: Dict[Tuple[str, int, str, int], Set[str]] = {}
    for connection in (value_types or {}).get("connections", []):
        key = (connection["outputExpression"], int(connection["outputIndex"]),
               connection["inputExpression"], int(connection["inputIndex"]))
        seen.setdefault(key, set()).add(connection["valueType"])
    return {key: next(iter(types)) for key, types in seen.items() if len(types) == 1}


def _build_input(
    path: str,
    input_value: Dict[str, Any],
    ids: Dict[str, str],
    out_names: Dict[str, List[str]],
    value_types: Dict[Tuple[str, int, str, int], str],
) -> Dict[str, Any]:
    index = int(input_value.get("index", 0))
    pin = input_value.get("property") or input_value.get("name") or f"Input{index}"
    entry: Dict[str, Any] = {"pin": pin}
    label = input_value.get("name")
    if label and label != pin:
        entry["label"] = label
    if input_value.get("required") is False:
        entry["optional"] = True

    source = input_value.get("source")
    if source is not None:
        source_path = source.get("expression")
        if source_path not in ids:
            raise ValueError(f"{path} input {pin} is connected to an expression outside this graph: {source_path}")
        entry["from"] = [ids[source_path],
                         _pin_ref(out_names[source_path], source.get("outputName"), source.get("outputIndex", 0))]
        if source.get("swizzle"):
            entry["swizzle"] = source["swizzle"]
        value_type = value_types.get((source_path, int(source.get("outputIndex", 0)), path, index))
        if value_type:
            entry["vt"] = value_type
    elif input_value.get("default") is not None:
        entry["default"] = input_value["default"]
    elif input_value.get("requiresBuiltinDefault"):
        entry["implicit"] = True
    return entry


def _build_node(
    path: str,
    expression: Dict[str, Any],
    ids: Dict[str, str],
    out_names: Dict[str, List[str]],
    value_types: Dict[Tuple[str, int, str, int], str],
) -> Dict[str, Any]:
    inputs = sorted(expression.get("inputs", []), key=lambda input_value: int(input_value.get("index", 0)))
    node: Dict[str, Any] = {
        "class": node_type(expression.get("class", "")),
        "pos": [int(expression.get("x", 0)), int(expression.get("y", 0))],
        "props": _rewrite_refs(expression.get("properties", {}), ids),
        "in": [_build_input(path, input_value, ids, out_names, value_types) for input_value in inputs],
        "out": out_names[path],
    }
    if expression.get("comment"):
        node["comment"] = expression["comment"]
    if expression.get("unserialized"):
        node["unserialized"] = expression["unserialized"]
    return node


def build_raw(bridge: Dict[str, Any], value_types: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
    """Convert one bridge graph dump (revision >= 2) into a raw IR document."""
    if int(bridge.get("revision", 0)) < 2:
        raise ValueError("MaterialGraphExporter bridge revision 2 or newer is required.")
    expressions = bridge.get("expressions")
    if not isinstance(expressions, dict):
        raise ValueError("Bridge response has no expressions object.")

    ids: Dict[str, str] = {}
    for path, expression in expressions.items():
        name = str(expression.get("name", ""))
        if not name:
            raise ValueError(f"Bridge expression {path} has no name.")
        node_id = name[len(_EXPRESSION_PREFIX):] if name.startswith(_EXPRESSION_PREFIX) else name
        if node_id in ids.values():
            raise ValueError(f"Two expressions share the node id {node_id!r}.")
        ids[path] = node_id

    out_names = {path: _output_names(expression) for path, expression in expressions.items()}
    type_index = _value_type_index(value_types)
    nodes = {ids[path]: _build_node(path, expressions[path], ids, out_names, type_index)
             for path in sorted(expressions, key=ids.get)}

    owner_class = str(bridge.get("ownerClass", ""))
    document: Dict[str, Any] = {
        "format": RAW_FORMAT,
        "version": RAW_VERSION,
        "kind": "material" if owner_class.endswith(".Material") else "function",
        "owner": bridge.get("owner", ""),
        "ownerClass": owner_class,
        "classes": {node_type(class_path): defaults
                    for class_path, defaults in sorted(bridge.get("classDefaults", {}).items())},
        "nodes": nodes,
    }

    outputs: Dict[str, Any] = {}
    for name, source in sorted(bridge.get("materialOutputs", {}).items()):
        if source.get("expression") not in ids:
            raise ValueError(f"Material output {name!r} refers to an expression outside this graph.")
        endpoint: Dict[str, Any] = {
            "from": [ids[source["expression"]],
                     _pin_ref(out_names[source["expression"]], source.get("outputName"), source.get("outputIndex", 0))]}
        if source.get("swizzle"):
            endpoint["swizzle"] = source["swizzle"]
        outputs[name] = endpoint
    if outputs:
        document["outputs"] = outputs

    groups = []
    for comment in bridge.get("comments", []):
        if not str(comment.get("text", "")).strip():
            continue
        members = sorted({ids[path] for path in comment.get("nodes", []) if path in ids})
        groups.append({"comment": str(comment["text"]), "nodes": members,
                       "source": comment.get("membershipSource", "")})
    if groups:
        document["groups"] = sorted(groups, key=lambda group: (group["comment"], group["nodes"]))

    for key in ("parameterGroups", "materialProps", "materialDefaults", "materialUnserialized"):
        if bridge.get(key):
            document[key] = bridge[key]
    return document


def function_references(graph: Dict[str, Any]) -> Tuple[List[str], List[str]]:
    """Return (referenced function asset paths, ids of call nodes with no reference)."""
    references: Set[str] = set()
    unresolved: List[str] = []
    for node_id, node in sorted(graph["nodes"].items()):
        if node["class"] != FUNCTION_CALL_TYPE:
            continue
        reference = node["props"].get(FUNCTION_PROPERTY)
        if isinstance(reference, str) and reference:
            references.add(reference)
        else:
            unresolved.append(node_id)
    return sorted(references), unresolved


def texture_paths(graph: Dict[str, Any]) -> List[str]:
    paths = {node["props"]["Texture"] for node in graph["nodes"].values()
             if isinstance(node["props"].get("Texture"), str) and node["props"]["Texture"].startswith("/")}
    paths.update(node["props"]["Atlas"] for node in graph["nodes"].values()
                 if node["class"] == "CurveAtlasRowParameter"
                 and isinstance(node["props"].get("Atlas"), str)
                 and node["props"]["Atlas"].startswith("/"))
    return sorted(paths)


def asset_file_stem(asset_path: str) -> str:
    name = asset_path.rsplit("/", 1)[-1].split(".", 1)[0]
    return re.sub(r"[^A-Za-z0-9_]", "_", name)


def path_suffix(asset_path: str) -> str:
    return hashlib.sha1(asset_path.encode("utf-8")).hexdigest()[:6]


def unique_stems(asset_paths: Iterable[str], taken: Iterable[str] = ()) -> Dict[str, str]:
    """Map each asset path to its file stem; a stem already used (case-insensitively) gets `_<6 hex of sha1(path)>`."""
    used = {name.lower() for name in taken}
    result: Dict[str, str] = {}
    for asset_path in sorted(set(asset_paths)):
        stem = asset_file_stem(asset_path)
        if stem.lower() in used:
            stem = f"{stem}_{path_suffix(asset_path)}"
            if stem.lower() in used:
                raise ValueError(f"Cannot derive a unique name for {asset_path}.")
        used.add(stem.lower())
        result[asset_path] = stem
    return result


def _dump(path: str, value: Any) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(value, handle, ensure_ascii=False, indent=2, sort_keys=True)
        handle.write("\n")


def _previous_textures(directory: str) -> Dict[str, Dict[str, Any]]:
    """Texture table entries of an earlier export whose file is still on disk."""
    manifest_path = os.path.join(directory, MANIFEST_FILE)
    if not os.path.isfile(manifest_path):
        return {}
    try:
        previous = _read_json(manifest_path).get("textures", {})
    except ValueError:
        return {}
    return {path: info for path, info in previous.items()
            if "file" in info and os.path.isfile(os.path.join(directory, info["file"]))}


def _remove_owned_files(directory: str) -> None:
    for name in (MATERIAL_FILE, MANIFEST_FILE, *(f"{stage}.hlsl" for stage in HLSL_STAGES)):
        path = os.path.join(directory, name)
        if os.path.isfile(path):
            os.remove(path)
    functions = os.path.join(directory, FUNCTIONS_DIRECTORY)
    if os.path.isdir(functions):
        for name in os.listdir(functions):
            if name.endswith(".json"):
                os.remove(os.path.join(functions, name))


def write_export(
    directory: str,
    material: Dict[str, Any],
    functions: Dict[str, Dict[str, Any]],
    manifest: Dict[str, Any],
    hlsl: Optional[Dict[str, Any]] = None,
    texture_files: Optional[Dict[str, str]] = None,
    instances: Optional[Dict[str, Dict[str, Any]]] = None,
) -> str:
    """Rewrite the export files in <directory> and return it.

    Only files the exporter owns are replaced (Material.json, manifest.json, Functions/*.json, the .hlsl sections), so
    files written next to them survive. Instances/ and Textures/ (with the texture table entries of the files still
    there) are kept, so instances and their override textures can be exported over several calls.

    texture_files maps an asset path to a source file to copy in; instances maps an instance asset path to its document.
    A function whose file stem is already taken by another function of the closure gets `_<6 hex of sha1(path)>` appended.
    """
    file_names = {path: f"{stem}.json" for path, stem in unique_stems(functions).items()}

    texture_names: Dict[str, str] = {}
    for texture_path, source_file in sorted((texture_files or {}).items()):
        if texture_path not in manifest.get("textures", {}):
            raise ValueError(f"Texture file given for {texture_path!r}, which is not in the manifest texture table.")
        file_name = asset_file_stem(texture_path) + os.path.splitext(source_file)[1].lower()
        if file_name in texture_names.values():
            raise ValueError(f"Two textures share the export file name {file_name!r}.")
        texture_names[texture_path] = file_name

    instance_names: Dict[str, str] = {}
    for instance_path in sorted(instances or {}):
        file_name = asset_file_stem(instance_path) + ".json"
        if file_name in instance_names.values():
            raise ValueError(f"Two material instances share the export file name {file_name!r}.")
        instance_names[instance_path] = file_name

    directory = os.path.abspath(directory)
    os.makedirs(directory, exist_ok=True)
    previous_textures = _previous_textures(directory)
    _remove_owned_files(directory)
    for instance_path, file_name in instance_names.items():
        _dump(os.path.join(directory, INSTANCES_DIRECTORY, file_name), instances[instance_path])
    _dump(os.path.join(directory, MATERIAL_FILE), material)
    for function_path, file_name in file_names.items():
        _dump(os.path.join(directory, FUNCTIONS_DIRECTORY, file_name), functions[function_path])

    document = dict(manifest)
    merged_textures = {**previous_textures, **{path: dict(info) for path, info in manifest.get("textures", {}).items()}}
    if merged_textures:
        document["textures"] = merged_textures
    if texture_names:
        os.makedirs(os.path.join(directory, TEXTURES_DIRECTORY), exist_ok=True)
        for texture_path, file_name in texture_names.items():
            shutil.copyfile(texture_files[texture_path], os.path.join(directory, TEXTURES_DIRECTORY, file_name))
            merged_textures[texture_path]["file"] = f"{TEXTURES_DIRECTORY}/{file_name}"
    document["format"] = MANIFEST_FORMAT
    document["version"] = RAW_VERSION
    document["graphs"] = {
        "material": MATERIAL_FILE,
        "functions": {path: f"{FUNCTIONS_DIRECTORY}/{name}" for path, name in file_names.items()},
    }
    if hlsl:
        hlsl_manifest = {key: value for key, value in hlsl.items() if key not in HLSL_STAGES}
        hlsl_manifest["files"] = {}
        for stage in HLSL_STAGES:
            if hlsl.get(stage):
                with open(os.path.join(directory, f"{stage}.hlsl"), "w", encoding="utf-8", newline="\n") as handle:
                    handle.write(hlsl[stage])
                hlsl_manifest["files"][stage] = f"{stage}.hlsl"
        document["hlsl"] = hlsl_manifest
    _dump(os.path.join(directory, MANIFEST_FILE), document)
    return directory


@dataclass
class Graph:
    label: str
    data: Dict[str, Any]

    @property
    def nodes(self) -> Dict[str, Any]:
        return self.data["nodes"]


@dataclass
class Export:
    directory: str
    data_directory: str
    manifest: Dict[str, Any]
    graphs: Dict[str, Graph]


def _read_json(path: str) -> Dict[str, Any]:
    with open(path, encoding="utf-8") as handle:
        return json.load(handle)


def _locate_export(path: str) -> Tuple[str, str]:
    """Return (export directory, directory holding manifest.json); earlier exports kept their files in raw/."""
    path = os.path.abspath(path)
    legacy = os.path.join(path, LEGACY_RAW_DIRECTORY)
    if os.path.isfile(os.path.join(path, MANIFEST_FILE)):
        if os.path.basename(path) == LEGACY_RAW_DIRECTORY:
            return os.path.dirname(path), path
        return path, path
    if os.path.isfile(os.path.join(legacy, MANIFEST_FILE)):
        return path, legacy
    raise ValueError(f"{path} contains no {MANIFEST_FILE}.")


def load_export(path: str) -> Export:
    directory, data_directory = _locate_export(path)
    manifest = _read_json(os.path.join(data_directory, MANIFEST_FILE))
    if manifest.get("format") != MANIFEST_FORMAT or manifest.get("version") != RAW_VERSION:
        raise ValueError(f"{data_directory} is not a version {RAW_VERSION} raw export.")

    graphs: Dict[str, Graph] = {}
    files = [(MATERIAL_LABEL, manifest["graphs"]["material"])]
    files += sorted(manifest["graphs"].get("functions", {}).items())
    for label, relative_path in files:
        data = _read_json(os.path.join(data_directory, relative_path))
        if data.get("format") != RAW_FORMAT or data.get("version") != RAW_VERSION:
            raise ValueError(f"{relative_path} is not a version {RAW_VERSION} raw graph.")
        graphs[label] = Graph(label, data)
    return Export(directory, data_directory, manifest, graphs)


def iter_refs(value: Any) -> Iterator[str]:
    if isinstance(value, dict):
        if set(value) == {"ref"} and isinstance(value["ref"], str):
            yield value["ref"]
        else:
            for item in value.values():
                yield from iter_refs(item)
    elif isinstance(value, list):
        for item in value:
            yield from iter_refs(item)


def dependencies(node: Dict[str, Any]) -> List[str]:
    sources = [entry["from"][0] for entry in node["in"] if "from" in entry]
    return sources + list(iter_refs(node["props"]))


def reachable_from(
    nodes: Dict[str, Any],
    roots: Iterable[str],
    follow: Optional[Callable[[str, Dict[str, Any]], List[str]]] = None,
) -> Set[str]:
    """Nodes reachable from roots; `follow(node_id, node)` lists the dependencies to walk, default all of them."""
    seen: Set[str] = set()
    pending = [root for root in roots if root in nodes]
    while pending:
        node_id = pending.pop()
        if node_id in seen:
            continue
        seen.add(node_id)
        found = follow(node_id, nodes[node_id]) if follow else dependencies(nodes[node_id])
        pending.extend(dep for dep in found if dep in nodes and dep not in seen)
    return seen


MATERIAL_ATTRIBUTES_OUTPUT = "MaterialAttributes"


def active_outputs(graph: Dict[str, Any]) -> Dict[str, Any]:
    """The root outputs UE compiles: with Use Material Attributes only that pin counts, the other connections are leftovers."""
    outputs = graph.get("outputs", {})
    if graph.get("kind") == "material" and graph.get("materialProps", {}).get("bUseMaterialAttributes"):
        return {name: endpoint for name, endpoint in outputs.items() if name == MATERIAL_ATTRIBUTES_OUTPUT}
    return outputs


def _pin_exists(outputs: List[str], pin: Any) -> bool:
    if isinstance(pin, int):
        return 0 <= pin < len(outputs)
    return pin in outputs


def _find_cycle(nodes: Dict[str, Any]) -> Optional[str]:
    state: Dict[str, int] = {}
    for start in sorted(nodes):
        if start in state:
            continue
        stack = [(start, iter(sorted(set(dependencies(nodes[start])))))]
        state[start] = 1
        while stack:
            node_id, remaining = stack[-1]
            advanced = False
            for dependency in remaining:
                if dependency not in nodes:
                    continue
                if state.get(dependency) == 1:
                    return dependency
                if dependency not in state:
                    state[dependency] = 1
                    stack.append((dependency, iter(sorted(set(dependencies(nodes[dependency]))))))
                    advanced = True
                    break
            if not advanced:
                state[node_id] = 2
                stack.pop()
    return None


def _validate_graph(label: str, data: Dict[str, Any], diagnostics: List[Diagnostic]) -> None:
    nodes = data["nodes"]

    def error(code: str, message: str, node_id: str = "") -> None:
        node = nodes.get(node_id)
        diagnostics.append(Diagnostic("error", code, message, label, node["class"] if node else "",
                                      nodes=[node_id] if node_id else []))

    for node_id, node in sorted(nodes.items()):
        pins = [entry["pin"] for entry in node["in"]]
        duplicates = sorted({pin for pin in pins if pins.count(pin) > 1})
        if duplicates:
            error("duplicate-pin", f"Input pins appear more than once: {duplicates}.", node_id)
        for entry in node["in"]:
            if "from" not in entry:
                continue
            source_id, source_pin = entry["from"]
            if source_id not in nodes:
                error("dangling-ref", f"Input {entry['pin']} reads missing node {source_id}.", node_id)
            elif not _pin_exists(nodes[source_id]["out"], source_pin):
                error("dangling-ref", f"Input {entry['pin']} reads missing output {source_pin!r} of {source_id}.", node_id)
        for ref in iter_refs(node["props"]):
            if ref not in nodes:
                error("dangling-ref", f"Property refers to missing node {ref}.", node_id)
        if node["class"] == NAMED_REROUTE_USAGE_TYPE:
            declaration = node["props"].get("Declaration")
            target = declaration.get("ref") if isinstance(declaration, dict) else None
            if target not in nodes or nodes[target]["class"] != NAMED_REROUTE_DECLARATION_TYPE:
                error("declaration-missing", "Named reroute usage has no declaration in this graph.", node_id)

    for name, endpoint in sorted(data.get("outputs", {}).items()):
        source_id, source_pin = endpoint["from"]
        if source_id not in nodes or not _pin_exists(nodes[source_id]["out"], source_pin):
            diagnostics.append(Diagnostic("error", "dangling-ref", f"Output {name} reads {source_id}.{source_pin}.", label))
    for group in data.get("groups", []):
        missing = [node_id for node_id in group["nodes"] if node_id not in nodes]
        if missing:
            diagnostics.append(Diagnostic("error", "dangling-ref", f"Group {group['comment']!r} lists missing nodes.",
                                          label, nodes=missing))

    cycle_node = _find_cycle(nodes)
    if cycle_node is not None:
        error("cycle", "The graph contains a dependency cycle.", cycle_node)


def _validate_functions(export: Export, diagnostics: List[Diagnostic]) -> None:
    known = set(export.graphs)
    calls: Dict[str, List[str]] = {}
    for label, graph in export.graphs.items():
        references, unresolved = function_references(graph.data)
        if unresolved:
            diagnostics.append(Diagnostic("error", "missing-function", "Function call node has no function reference.",
                                          label, FUNCTION_CALL_TYPE, nodes=unresolved))
        for reference in references:
            if reference not in known:
                diagnostics.append(Diagnostic("error", "missing-function",
                                              f"Referenced function {reference} was not exported.", label,
                                              FUNCTION_CALL_TYPE, reference))
        calls[label] = [reference for reference in references if reference in known]

    state: Dict[str, int] = {}

    def visit(label: str) -> Optional[str]:
        state[label] = 1
        for callee in calls[label]:
            if state.get(callee) == 1:
                return callee
            if callee not in state:
                found = visit(callee)
                if found:
                    return found
        state[label] = 2
        return None

    for label in sorted(calls):
        if label not in state:
            cycle = visit(label)
            if cycle:
                diagnostics.append(Diagnostic("error", "function-cycle", f"Function {cycle} calls itself.", cycle))
                break


def validate(export: Export) -> List[Diagnostic]:
    diagnostics: List[Diagnostic] = []
    for label, graph in export.graphs.items():
        _validate_graph(label, graph.data, diagnostics)
    _validate_functions(export, diagnostics)
    return diagnostics
