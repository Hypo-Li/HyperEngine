"""Function translation library shared by every material export: one shader source per UE material function."""

from __future__ import annotations

import hashlib
import json
import os
import re
from dataclasses import dataclass
from typing import Any, Dict, List, Optional

from audit import live_nodes
from graph_ir import FUNCTION_CALL_TYPE, FUNCTION_PROPERTY, MATERIAL_LABEL, Export, asset_file_stem, path_suffix
from rules import Rulebook

LIBRARY_DIRECTORY = "FunctionLibrary"
LIBRARY_EXTENSION = ".slang"
REUSE, STALE, MISSING, CONFLICT, DRAFT = "reuse", "stale", "missing", "conflict", "draft"
DRAFT_MARKER = "TODO(mgx)"

_HEADER_LINE = re.compile(r"^//\s*(ue-function|hash|name):\s*(.*?)\s*$")
_IDENTIFIER = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
_UNSAFE_SEGMENT = re.compile(r'[<>:"\\|?*]')


@dataclass
class CacheHeader:
    function: str
    hash: str
    name: str


@dataclass
class FunctionEntry:
    path: str
    file: str
    relative: str
    hash: str
    name: str
    status: str
    detail: str = ""

    @property
    def header(self) -> str:
        return format_header(self.path, self.hash, self.name)


def default_library(export: Export) -> str:
    current = os.path.dirname(os.path.abspath(export.directory))
    while True:
        candidate = os.path.join(current, LIBRARY_DIRECTORY)
        if os.path.isdir(candidate) or os.path.basename(current) == "HyperEngineExports":
            return candidate
        parent = os.path.dirname(current)
        if parent == current:
            break
        current = parent
    return os.path.join(os.path.dirname(export.directory), LIBRARY_DIRECTORY)


def relative_file(function_path: str) -> str:
    """The asset path without the project level or the object suffix: /Engine/Functions/A/MF_X.MF_X -> Engine/Functions/A/MF_X.slang."""
    segments = [segment for segment in function_path.split("/") if segment]
    segments[-1] = segments[-1].split(".", 1)[0]
    safe = [_UNSAFE_SEGMENT.sub("_", segment) if segment not in (".", "..") else "_" for segment in segments]
    return "/".join(safe) + LIBRARY_EXTENSION


def semantic_hash(graph: Dict[str, Any]) -> str:
    """Hash of what a function computes: node classes, properties, pins and outputs; not layout, comments, groups or value types."""
    nodes = {node_id: {"class": node["class"], "props": node["props"],
                       "in": [{key: value for key, value in entry.items() if key != "vt"} for entry in node["in"]],
                       "out": node["out"]}
             for node_id, node in graph["nodes"].items()}
    document = {"classes": graph.get("classes", {}), "nodes": nodes, "outputs": graph.get("outputs", {})}
    text = json.dumps(document, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    return hashlib.sha1(text.encode("utf-8")).hexdigest()[:12]


def format_header(function_path: str, graph_hash: str, name: str) -> str:
    return f"// ue-function: {function_path}\n// hash: {graph_hash}\n// name: {name}"


def parse_header(text: str) -> Optional[CacheHeader]:
    found: Dict[str, str] = {}
    for line in text.splitlines():
        match = _HEADER_LINE.match(line)
        if not match:
            break
        found[match.group(1)] = match.group(2)
    if set(found) != {"ue-function", "hash", "name"}:
        return None
    return CacheHeader(found["ue-function"], found["hash"], found["name"])


def live_functions(export: Export, rulebook: Rulebook) -> List[str]:
    """Function asset paths called from live nodes, callee before caller."""
    order: List[str] = []
    seen = set()

    def visit(label: str) -> None:
        graph = export.graphs[label].data
        live = live_nodes(graph, rulebook)
        callees = set()
        for node_id in live:
            node = graph["nodes"][node_id]
            callee = node["props"].get(FUNCTION_PROPERTY)
            if node["class"] == FUNCTION_CALL_TYPE and isinstance(callee, str) and callee in export.graphs:
                callees.add(callee)
        for callee in sorted(callees):
            if callee not in seen:
                seen.add(callee)
                visit(callee)
                order.append(callee)

    visit(MATERIAL_LABEL)
    return order


def _suggest_name(function_path: str, taken: set) -> str:
    base = re.sub(r"[^A-Za-z0-9_]", "_", asset_file_stem(function_path))
    if base[:1].isdigit():
        base = "_" + base
    return base if base not in taken else f"{base}_{path_suffix(function_path)}"


def library_status(export: Export, rulebook: Rulebook, library: str) -> List[FunctionEntry]:
    """One entry per live function, callee first; status is reuse, stale, missing or conflict."""
    entries: List[FunctionEntry] = []
    for function_path in live_functions(export, rulebook):
        relative = relative_file(function_path)
        file = os.path.join(library, *relative.split("/"))
        current = semantic_hash(export.graphs[function_path].data)
        entry = FunctionEntry(function_path, file, relative, current, "", MISSING)
        if os.path.isfile(file):
            with open(file, encoding="utf-8") as handle:
                text = handle.read()
            header = parse_header(text)
            if header is None:
                entry.status, entry.detail = CONFLICT, "the file has no ue-function/hash/name header"
            elif header.function != function_path:
                entry.status, entry.detail = CONFLICT, f"the file belongs to {header.function}"
            elif not _IDENTIFIER.match(header.name):
                entry.status, entry.detail = CONFLICT, f"header name {header.name!r} is not an identifier"
            else:
                entry.name = header.name
                entry.status = REUSE if header.hash == current else STALE
                if entry.status == STALE:
                    entry.detail = f"the graph changed since the file was written (file hash {header.hash}, graph hash {current})"
                elif DRAFT_MARKER in text:
                    entry.status, entry.detail = DRAFT, f"the file still contains {DRAFT_MARKER} markers"
        entries.append(entry)

    taken = {entry.name for entry in entries if entry.name}
    for entry in entries:
        if not entry.name:
            entry.name = _suggest_name(entry.path, taken)
            taken.add(entry.name)
    return entries


def name_clashes(entries: List[FunctionEntry]) -> Dict[str, List[str]]:
    by_name: Dict[str, List[str]] = {}
    for entry in entries:
        by_name.setdefault(entry.name, []).append(entry.path)
    return {name: paths for name, paths in by_name.items() if len(paths) > 1}


def problems(entries: List[FunctionEntry]) -> List[str]:
    """Reasons the library cannot be used as it is, one line each."""
    lines: List[str] = []
    for entry in entries:
        if entry.status == MISSING:
            lines.append(f"{entry.path}: no translation at {entry.file}")
        elif entry.status != REUSE:
            lines.append(f"{entry.path}: {entry.status} ({entry.detail}) at {entry.file}")
    for name, paths in sorted(name_clashes(entries).items()):
        lines.append(f"shader name {name!r} is used by {', '.join(paths)}")
    return lines


def declared_arity(file: str, name: str) -> Optional[int]:
    """How many parameters the definition of `name` in a library file declares, a texture and its sampler counting as two."""
    with open(file, encoding="utf-8") as handle:
        text = handle.read()
    code = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    code = re.sub(r"//[^\n]*", " ", code)
    match = re.search(rf"\b{re.escape(name)}\s*\(", code)
    if match is None:
        return None
    depth, start, count, seen = 1, match.end(), 0, False
    for index in range(start, len(code)):
        char = code[index]
        if char in "(<":
            depth += 1
        elif char in ")>":
            depth -= 1
            if depth == 0:
                return count + int(seen)
        elif char == "," and depth == 1:
            count += 1
        elif not char.isspace():
            seen = True
    return None


def sources(entries: List[FunctionEntry]) -> List[str]:
    texts: List[str] = []
    for entry in entries:
        with open(entry.file, encoding="utf-8") as handle:
            texts.append(handle.read().strip())
    return texts


def redefinitions(entries: List[FunctionEntry], text: str) -> List[str]:
    """Names of library functions that `text` defines again."""
    code = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    code = re.sub(r"//[^\n]*", " ", code)
    return [entry.name for entry in entries
            if re.search(rf"\b{re.escape(entry.name)}\s*\([^;{{}}]*\)\s*(?::\s*\w+\s*)?\{{", code)]
