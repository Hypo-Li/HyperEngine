"""One compact work order for an export: what the audit found, what is left to translate, and what to decide."""

from __future__ import annotations

import re
from collections import Counter
from typing import Dict, List

import library
from audit import audit
from emit import TODO, emit_export
from graph_ir import MATERIAL_LABEL, Export, asset_file_stem
from instances import load_instances
from params import collect_parameters
from rules import Rulebook
from scaffold import ScaffoldError, build_spec

_MAX_LISTED = 10


def _short(label: str) -> str:
    return "Material" if label == MATERIAL_LABEL else asset_file_stem(label)


def _todo_reasons(texts: List[str]) -> Counter:
    reasons: Counter = Counter()
    for text in texts:
        for line in re.findall(rf"//\s*{re.escape(TODO)}: ([^\n]*)", text):
            match = re.search(r"is a (\w+)(?: node)?[,;]", line)
            if match and "no emit rule" in line:
                reasons[f"{match.group(1)}: no emit rule"] += 1
            elif match and "Custom" in line:
                reasons["Custom: pasted UE HLSL, review"] += 1
            elif "is unconnected and has no default" in line:
                reasons["a function input without a value"] += 1
            else:
                reasons[re.sub(r"\b\w+_\d+\b", "<node>", line.strip())[:80]] += 1
        reasons["an output whose type could not be told"] += len(re.findall(rf"/\*{re.escape(TODO)}: the type of output", text))
    return +reasons


def build_plan(export: Export, rulebook: Rulebook, library_directory: str) -> List[str]:
    stem = asset_file_stem(export.manifest["owner"])
    lines = [f"{export.manifest['owner']}"]

    report = audit(export, rulebook)
    counts = report["counts"]
    lines.append(f"audit: {counts['error']} error(s), {counts['warn']} warning(s)"
                 + ("" if report["valid"] else "  -> fix these first, scaffold refuses to run"))
    for item in [d for d in report["diagnostics"] if d["severity"] == "error"][:_MAX_LISTED]:
        nodes = item.get("nodes", [])
        lines.append(f"  [error] {item['code']} {item.get('type', '')} {item.get('detail', '')}".rstrip()
                     + f" in {_short(item['graph']) if item.get('graph') else 'the export'}"
                     + (f" ({len(nodes)} node(s))" if nodes else ""))
    hidden = counts["error"] - _MAX_LISTED
    if hidden > 0:
        lines.append(f"  ... and {hidden} more (mgx audit)")
    for item in report["diagnostics"]:
        if item["code"] in ("valuetype-missing", "hlsl-missing"):
            lines.append(f"  [warn] {item['code']}: {item['message'][:100]}")

    found = collect_parameters(export, rulebook)
    kinds = Counter(parameter.kind for parameter in found.parameters)
    lines.append("parameters: " + (", ".join(f"{count} {kind}" for kind, count in sorted(kinds.items())) or "none")
                 + f"; {len(found.private_textures)} private texture(s)")
    try:
        spec, spec_report = build_spec(export, rulebook, asset=f"Project/Materials/{stem}",
                                       texture_dir=f"Project/Textures/{stem}", instances=load_instances(export))
    except ScaffoldError as error:
        lines.append("settings: scaffold cannot build a spec yet:")
        lines += [f"  {message}" for message in error.errors[:_MAX_LISTED]]
    else:
        material = spec["materials"][0]
        extras = [f"{key}={material[key]}" for key in ("doubleSided", "alphaCutoff", "anisotropic") if material.get(key)]
        lines.append(f"settings: domain={material['domain']} blend={material['blend']} shading={material['shading']}"
                     + ("; " + ", ".join(extras) if extras else ""))
        changed = [line.strip()[6:] for line in spec_report if line.strip().startswith("note:") and "compression" in line]
        lines.append(f"textures: {len(spec['textures'])}" + (f"; compression changed on {len(changed)} (the report lists them)" if changed else "")
                     + f"; instances: {len(spec.get('instances', []))}")

    drafts, entries = emit_export(export, rulebook, library_directory)
    statuses = Counter(entry.status for entry in entries)
    lines.append(f"functions: {len(entries)} live  (" + ", ".join(f"{count} {name}" for name, count in sorted(statuses.items())) + ")")
    work = [(drafts[entry.path].todos, entry) for entry in entries if entry.status != library.REUSE]
    clean = [entry for todos, entry in work if todos == 0 and entry.status in (library.MISSING, library.STALE)]
    needing = sorted(((todos, entry) for todos, entry in work if todos > 0), key=lambda item: -item[0])
    if clean:
        lines.append(f"  {len(clean)} draft(s) without TODO(mgx): mgx emit --install writes them into the library")
    for todos, entry in needing[:_MAX_LISTED]:
        lines.append(f"  {library.relative_file(entry.path)}: {todos} TODO(mgx)" + (f"  [{entry.status}]" if entry.status != library.MISSING else ""))
    if len(needing) > _MAX_LISTED:
        lines.append(f"  ... and {len(needing) - _MAX_LISTED} more")
    for entry in entries:
        if entry.status == library.CONFLICT:
            lines.append(f"  conflict: {entry.path} ({entry.detail}); ask the user")
    reasons = _todo_reasons([draft.text for draft in drafts.values()])
    if reasons:
        lines.append("  open points: " + "; ".join(f"{name} x{count}" for name, count in reasons.most_common(_MAX_LISTED)))
    lines.append(f"material draft: {drafts[MATERIAL_LABEL].todos} TODO(mgx)")

    steps: List[str] = []
    if not report["valid"]:
        steps.append("fix the audit errors (add rules or tell the user about unsupported nodes)")
    if clean or needing:
        steps.append("mgx emit --install, then finish the drafts that still have TODO(mgx) and copy them into the library")
    steps.append(f"copy emitted/Material.slang to {stem}.slang and finish it, compare with pixel.hlsl")
    steps.append("mgx scaffold ... --source, then AssetCreator --validate")
    lines.append("next: " + "; ".join(f"{index}. {step}" for index, step in enumerate(steps, 1)))
    return lines
