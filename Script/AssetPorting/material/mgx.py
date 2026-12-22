"""Offline tools for raw material graph exports: audit and rule linting."""

from __future__ import annotations

import argparse
import json
import os
import sys
from typing import Dict, List

import library
from audit import audit, lint_rules
from emit import EMITTED_DIRECTORY, emit_export, write_drafts
from graph_ir import asset_file_stem, load_export
from instances import load_instances
from lower import LOWERED_DIRECTORY, lower_export, lower_graph
from plan import build_plan
from rules import Rulebook
from scaffold import ScaffoldError, build_spec
from trace import Tracer, TraceError, function_name, resolve_graph


def _rulebook(path: str) -> Rulebook:
    return Rulebook.load(path) if path else Rulebook.load_default()


def cmd_audit(args: argparse.Namespace) -> int:
    export = load_export(args.directory)
    report = audit(export, _rulebook(args.rules))
    output_path = args.out or os.path.join(export.directory, "audit.json")
    with open(output_path, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(report, handle, ensure_ascii=False, indent=2)
        handle.write("\n")

    counts = report["counts"]
    print(f"{report['owner']}: {len(report['graphs'])} graph(s), "
          f"{counts['error']} error(s), {counts['warn']} warning(s), {counts['info']} info")
    for item in report["diagnostics"]:
        if item["severity"] == "info" and not args.verbose:
            continue
        where = item.get("graph", "")
        nodes = item.get("nodes", [])
        shown = ", ".join(nodes[:6]) + (f", ... (+{len(nodes) - 6})" if len(nodes) > 6 else "")
        print(f"  [{item['severity']}] {item['code']} {where} {item['message']}" + (f" nodes: {shown}" if nodes else ""))
    print(f"Wrote {output_path}")
    return 0 if report["valid"] or args.allow_errors else 1


def cmd_lint_rules(args: argparse.Namespace) -> int:
    exports = [load_export(directory) for directory in args.directories]
    report = lint_rules(exports, _rulebook(args.rules))
    print(f"Node types seen: {len(report['typeCounts'])}")
    print(f"Unruled ({len(report['unruled'])}): {', '.join(report['unruled']) or '-'}")
    for problem in report["problems"]:
        print(f"  problem: {problem}")
    if args.verbose:
        print(f"Ruled but never seen ({len(report['unseen'])}): {', '.join(report['unseen']) or '-'}")
        print(f"Pin rules never matched ({len(report['unseenPins'])}): {', '.join(report['unseenPins']) or '-'}")
    return 1 if report["problems"] else 0


def _library_directory(args: argparse.Namespace, export) -> str:
    return os.path.abspath(args.functions) if args.functions else library.default_library(export)


def cmd_functions(args: argparse.Namespace) -> int:
    export = load_export(args.directory)
    rulebook = _rulebook(args.rules)
    directory = _library_directory(args, export)
    entries = library.library_status(export, rulebook, directory)
    clashes = library.name_clashes(entries)
    print(f"{export.manifest['owner']}: {len(entries)} live function(s), library {directory}")
    for entry in entries:
        print(f"  [{entry.status}] {entry.path}")
        print(f"      file: {entry.relative}  name: {entry.name}")
        if entry.detail:
            print(f"      {entry.detail}")
        if entry.status != library.REUSE:
            print("      header to write:")
            print("\n".join(f"        {line}" for line in entry.header.splitlines()))
    for name, paths in sorted(clashes.items()):
        print(f"  error: shader name {name!r} is used by {', '.join(paths)}")
    conflicts = [entry for entry in entries if entry.status == library.CONFLICT]
    return 1 if conflicts or clashes else 0


def cmd_plan(args: argparse.Namespace) -> int:
    export = load_export(args.directory)
    rulebook = _rulebook(args.rules)
    print("\n".join(build_plan(export, rulebook, _library_directory(args, export))))
    return 0


def cmd_emit(args: argparse.Namespace) -> int:
    export = load_export(args.directory)
    rulebook = _rulebook(args.rules)
    drafts, entries = emit_export(export, rulebook, _library_directory(args, export))
    directory = os.path.abspath(args.out) if args.out else os.path.join(export.directory, EMITTED_DIRECTORY)
    files, skipped = write_drafts(export, drafts, entries, directory, args.install, args.all)
    for item in files:
        print(f"  {item.relative}: {item.lines} lines, {item.todos} TODO(mgx)" + (f"  [{item.note}]" if item.note else ""))
    for path in skipped:
        print(f"  not drafted, the library already has it: {path}")
    print(f"Wrote {directory}")
    return 0


def _default_project_asset(export: Export, stem: str) -> str:
    owner = str(export.manifest.get("owner") or "")
    package_path = owner.split(".", 1)[0].strip("/")
    parts = [part for part in package_path.split("/") if part]
    if parts and parts[0] in ("Game", "Engine"):
        parts = parts[1:]
    if parts:
        return "Project/" + "/".join(parts)
    return f"Project/{stem}"


def cmd_scaffold(args: argparse.Namespace) -> int:
    export = load_export(args.directory)
    stem = asset_file_stem(export.manifest["owner"])
    if args.out and not args.source:
        print("--out needs --source: the spec points at the material source file.", file=sys.stderr)
        return 64

    report = audit(export, _rulebook(args.rules))
    errors = [item for item in report["diagnostics"] if item["severity"] == "error"]
    if errors:
        for item in errors:
            nodes = item.get("nodes", [])
            shown = ", ".join(nodes[:6]) + (f", ... (+{len(nodes) - 6})" if len(nodes) > 6 else "")
            print(f"error: audit {item['code']} {item.get('graph', '')} {item['message']}" + (f" nodes: {shown}" if nodes else ""),
                  file=sys.stderr)
        print("The export has audit errors, so the parameter list could be incomplete; fix them first (mgx audit).", file=sys.stderr)
        return 2

    source_text = None
    source_file = ""
    if args.source:
        user_texts = []
        for path in args.source:
            with open(path, encoding="utf-8") as handle:
                user_texts.append(handle.read())
        entries = library.library_status(export, _rulebook(args.rules), _library_directory(args, export))
        failures = library.problems(entries)
        failures += [f"the source defines {name}, which comes from the function library"
                     for name in library.redefinitions(entries, "\n".join(user_texts))]
        if failures:
            for line in failures:
                print(f"error: {line}", file=sys.stderr)
            print("Run `mgx functions` for the headers to write.", file=sys.stderr)
            return 2
        texts = library.sources(entries) + user_texts
        source_text = "\n\n".join(texts)
        if args.out:
            spec_directory = os.path.dirname(os.path.abspath(args.out))
            target = os.path.abspath(args.source[0])
            if len(texts) > 1:
                target = os.path.splitext(os.path.abspath(args.out))[0] + ".slang"
                if target in {os.path.abspath(path) for path in args.source}:
                    print(f"error: {target} is both a --source and the combined output.", file=sys.stderr)
                    return 64
                with open(target, "w", encoding="utf-8", newline="\n") as handle:
                    handle.write(source_text + "\n")
            try:
                source_file = os.path.relpath(target, spec_directory)
            except ValueError:
                source_file = target

    overrides = {key: value for key in ("domain", "blend", "shading") if (value := getattr(args, key))}
    private_names = {}
    for item in args.private_name:
        texture_stem, separator, shader_name = item.partition("=")
        if not separator or not texture_stem or not shader_name:
            print(f"--private-name expects <TextureAssetName>=<ShaderName>, got {item!r}", file=sys.stderr)
            return 64
        private_names[texture_stem] = shader_name
    default_asset = _default_project_asset(export, stem)
    default_texture_dir = default_asset.rsplit("/", 1)[0]
    try:
        spec, report = build_spec(
            export, _rulebook(args.rules),
            asset=args.asset or default_asset,
            texture_dir=args.texture_dir or default_texture_dir,
            source_text=source_text, source_file=source_file, overrides=overrides,
            private_names=private_names, on_exists=args.on_exists,
            instances=load_instances(export), instance_dir=args.instance_dir)
    except ScaffoldError as error:
        for line in error.errors:
            print(f"error: {line}", file=sys.stderr)
        return 2

    print("\n".join(report))
    if args.out:
        with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(spec, handle, ensure_ascii=False, indent=2)
            handle.write("\n")
        print(f"Wrote {args.out}")
    return 0


def _parse_overrides(items: List[str]) -> Dict[str, bool] | None:
    overrides: Dict[str, bool] = {}
    for item in items:
        name, separator, value = item.rpartition("=")
        if not separator or value.lower() not in ("true", "false"):
            print(f"--set expects <ParameterName>=true|false, got {item!r}", file=sys.stderr)
            return None
        overrides[name] = value.lower() == "true"
    return overrides


def cmd_lower(args: argparse.Namespace) -> int:
    export = load_export(args.directory)
    overrides = _parse_overrides(args.set)
    if overrides is None:
        return 64
    rulebook = _rulebook(args.rules)
    try:
        if args.graph or args.target:
            lines = lower_graph(export, rulebook, resolve_graph(export, args.graph or "Material"),
                                args.target or None, overrides, args.defaults)
            print("\n".join(lines))
            return 0
        directory = os.path.abspath(args.out) if args.out else os.path.join(export.directory, LOWERED_DIRECTORY)
        for relative, count in lower_export(export, rulebook, directory, overrides, args.defaults):
            print(f"  {relative}: {count} lines")
        print(f"Wrote {directory}")
    except TraceError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    return 0


def cmd_trace(args: argparse.Namespace) -> int:
    export = load_export(args.directory)
    overrides = _parse_overrides(args.set)
    if overrides is None:
        return 64
    try:
        tracer = Tracer(export, _rulebook(args.rules), resolve_graph(export, args.graph),
                        overrides=overrides, fold_defaults=args.defaults)
        for target in args.target or tracer.targets():
            lines = tracer.trace(target)
            print(f"=== {function_name(export, tracer.label) if tracer.label != 'Material' else 'Material'} / {target} ===")
            print("\n".join(lines))
            print()
    except TraceError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Offline tools for raw material graph exports.")
    parser.add_argument("--rules", default="", help="Node rule file; defaults to rules/nodes.json.")
    commands = parser.add_subparsers(dest="command", required=True)

    audit_parser = commands.add_parser("audit", help="Validate an export and report everything the rules do not cover.")
    audit_parser.add_argument("directory", help="Material export directory.")
    audit_parser.add_argument("--out", default="", help="Report path; defaults to <directory>/audit.json.")
    audit_parser.add_argument("--allow-errors", action="store_true", help="Exit 0 even when errors were found.")
    audit_parser.add_argument("--verbose", action="store_true")
    audit_parser.set_defaults(func=cmd_audit)

    functions_parser = commands.add_parser(
        "functions", help="List the live material functions with the state of their translation in the function library.")
    functions_parser.add_argument("directory", help="Material export directory.")
    functions_parser.add_argument("--functions", default="", help="Function library directory; default <export root>/FunctionLibrary, next to the material export directories.")
    functions_parser.set_defaults(func=cmd_functions)

    scaffold_parser = commands.add_parser(
        "scaffold", help="List the parameters and build an AssetCreator spec for the material written against them.")
    scaffold_parser.add_argument("directory", help="Material export directory.")
    scaffold_parser.add_argument("--functions", default="", help="Function library directory; default <export root>/FunctionLibrary.")
    scaffold_parser.add_argument("--source", action="append", default=[], help="A .slang file of the material (the root file; repeat it for several). The library files of the live functions are put in front, callee first, and everything is joined into <out>.slang. Parameters the source does not reference are dropped.")
    scaffold_parser.add_argument("--out", default="", help="Spec path to write; without it only the report is printed.")
    scaffold_parser.add_argument("--asset", default="", help="Material asset path; default mirrors UE path under Project/.")
    scaffold_parser.add_argument("--texture-dir", default="", help="Texture asset directory; default is the material's directory.")
    scaffold_parser.add_argument("--domain", default="", help="Override the material domain.")
    scaffold_parser.add_argument("--blend", default="", help="Override the blend mode (for example opaque for a masked material whose mask is constant).")
    scaffold_parser.add_argument("--shading", default="", help="Override the shading model.")
    scaffold_parser.add_argument("--instance-dir", default="", help="Directory for the generated Material Instance assets; default is the material's directory.")
    scaffold_parser.add_argument("--private-name", action="append", default=[], help="<TextureAssetName>=<ShaderName>: name a private texture (a plain TextureSample); default is the asset name. Repeatable.")
    scaffold_parser.add_argument("--on-exists", default="error", choices=["error", "skip", "replace"], help="onExists for the material.")
    scaffold_parser.set_defaults(func=cmd_scaffold)

    trace_parser = commands.add_parser(
        "trace", help="Print the dependency tree behind an output with implicit pin values, switches and function defaults resolved.")
    trace_parser.add_argument("directory", help="Material export directory.")
    trace_parser.add_argument("--graph", default="Material", help="Material, or a function name or asset path (the path when the name is ambiguous).")
    trace_parser.add_argument("--target", action="append", default=[], help="A root output, a function output name or a node id; repeatable. Default: every output.")
    trace_parser.add_argument("--set", action="append", default=[], help="<ParameterName>=true|false: fold the static switches driven by that parameter to one branch. Repeatable.")
    trace_parser.add_argument("--defaults", action="store_true", help="Fold every static switch to its default, which is the permutation UE compiled into pixel.hlsl.")
    trace_parser.set_defaults(func=cmd_trace)

    lower_parser = commands.add_parser(
        "lower", help="Write the flat, ordered node list of the material and of every function it calls, one line per node.")
    lower_parser.add_argument("directory", help="Material export directory.")
    lower_parser.add_argument("--out", default="", help="Directory to write into; default <directory>/lowered.")
    lower_parser.add_argument("--graph", default="", help="Print one graph (Material, a function name or asset path) instead of writing the files.")
    lower_parser.add_argument("--target", action="append", default=[], help="With --graph: only this output or node id; repeatable.")
    lower_parser.add_argument("--set", action="append", default=[], help="<ParameterName>=true|false: fold the static switches driven by that parameter. Repeatable.")
    lower_parser.add_argument("--defaults", action="store_true", help="Fold every static switch to its default.")
    lower_parser.set_defaults(func=cmd_lower)

    plan_parser = commands.add_parser(
        "plan", help="One compact work order: audit result, settings, parameters, the state of every function and what to do next.")
    plan_parser.add_argument("directory", help="Material export directory.")
    plan_parser.add_argument("--functions", default="", help="Function library directory; default <export root>/FunctionLibrary.")
    plan_parser.set_defaults(func=cmd_plan)

    emit_parser = commands.add_parser(
        "emit", help="Write a mechanical slang draft of the material and of the functions the library lacks; what a rule cannot decide is TODO(mgx).")
    emit_parser.add_argument("directory", help="Material export directory.")
    emit_parser.add_argument("--functions", default="", help="Function library directory; default <export root>/FunctionLibrary.")
    emit_parser.add_argument("--out", default="", help="Directory to write into; default <directory>/emitted.")
    emit_parser.add_argument("--install", action="store_true", help="Also write each function draft without TODO(mgx) into the library when the library lacks it or has it stale.")
    emit_parser.add_argument("--all", action="store_true", help="Also draft the functions the library already has.")
    emit_parser.set_defaults(func=cmd_emit)

    lint_parser = commands.add_parser("lint-rules", help="Check the rules against saved exports.")
    lint_parser.add_argument("directories", nargs="+")
    lint_parser.add_argument("--verbose", action="store_true")
    lint_parser.set_defaults(func=cmd_lint_rules)
    return parser


def main(argv: List[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
