"""Merge multiple material spec.json files into one batch AssetCreator run.

Collects spec.json files under an export directory, converts relative source paths to
absolute paths, deduplicates shared textures by asset path, and runs AssetCreator once
(with optional fallback to per-spec retry on failure).
"""

import argparse
import json
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "mesh"))
from batch_static_meshes import ASSET_CREATOR


def _absolutize_path(raw: str, base_dir: Path) -> str:
    p = Path(raw)
    if not p.is_absolute():
        p = (base_dir / p).resolve()
    return str(p)


def collect_specs(export_directory: Path, on_exists_override: str | None) -> tuple[list[dict], list[str]]:
    specs = []
    errors = []
    for spec_path in sorted(export_directory.rglob("spec.json")):
        if "emitted" in spec_path.parts or "lowered" in spec_path.parts:
            continue
        try:
            data = json.loads(spec_path.read_text(encoding="utf-8"))
            if not isinstance(data, dict):
                raise ValueError("top-level JSON must be an object")
            base_dir = spec_path.parent
            for tex in data.get("textures", []):
                if "source" in tex:
                    tex["source"] = _absolutize_path(tex["source"], base_dir)
                if on_exists_override is not None:
                    tex["onExists"] = on_exists_override
            for mat in data.get("materials", []):
                if "sourceFile" in mat:
                    mat["sourceFile"] = _absolutize_path(mat["sourceFile"], base_dir)
                if "vertexPositionOffsetSourceFile" in mat:
                    mat["vertexPositionOffsetSourceFile"] = _absolutize_path(
                        mat["vertexPositionOffsetSourceFile"], base_dir
                    )
                if on_exists_override is not None:
                    mat["onExists"] = on_exists_override
            for inst in data.get("instances", []):
                if on_exists_override is not None:
                    inst["onExists"] = on_exists_override
            if data.get("textures") or data.get("materials") or data.get("instances"):
                specs.append({"path": spec_path, "data": data})
        except (OSError, ValueError, TypeError) as exc:
            errors.append(f"{spec_path}: {exc}")
    return specs, errors


def merge_specs(specs: list[dict]) -> dict:
    seen_textures: dict[str, dict] = {}
    seen_materials: dict[str, dict] = {}
    seen_instances: dict[str, dict] = {}

    for entry in specs:
        data = entry["data"]
        for tex in data.get("textures", []):
            seen_textures.setdefault(tex["asset"], tex)
        for mat in data.get("materials", []):
            if mat["asset"] in seen_materials:
                raise ValueError(f"duplicate material asset in batch: {mat['asset']}")
            seen_materials[mat["asset"]] = mat
        for inst in data.get("instances", []):
            if inst["asset"] in seen_instances:
                raise ValueError(f"duplicate instance asset in batch: {inst['asset']}")
            seen_instances[inst["asset"]] = inst

    merged: dict = {}
    if seen_textures:
        merged["textures"] = list(seen_textures.values())
    if seen_materials:
        merged["materials"] = list(seen_materials.values())
    if seen_instances:
        merged["instances"] = list(seen_instances.values())
    return merged


def run_creator(spec_data: dict, validate_only: bool) -> tuple[bool, str]:
    with tempfile.TemporaryDirectory(prefix="ue_mat_batch_") as directory:
        spec_path = Path(directory) / "spec.json"
        spec_path.write_text(json.dumps(spec_data, ensure_ascii=False, indent=2), encoding="utf-8")

        validate = subprocess.run([str(ASSET_CREATOR), str(spec_path), "--validate"], text=True, capture_output=True)
        if validate.returncode != 0:
            return False, validate.stdout + validate.stderr
        if validate_only:
            return True, validate.stdout + validate.stderr

        result = subprocess.run([str(ASSET_CREATOR), str(spec_path)], text=True, capture_output=True)
        return result.returncode == 0, result.stdout + result.stderr


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export_directory", type=Path, help="Directory containing material spec.json files")
    parser.add_argument("--on-exists", choices=("error", "skip", "replace", "update"), default=None,
                        help="Override onExists policy for all entries in the merged batch")
    parser.add_argument("--validate-only", action="store_true")
    parser.add_argument("--no-fallback", action="store_true",
                        help="Do not retry individual specs if the merged batch fails")
    args = parser.parse_args()

    if not ASSET_CREATOR.is_file():
        parser.error(f"Release AssetCreator not found at {ASSET_CREATOR}")
    if not args.export_directory.is_dir():
        parser.error(f"export directory not found: {args.export_directory}")

    specs, errors = collect_specs(args.export_directory, args.on_exists)
    for err in errors:
        print(f"ERROR: {err}", file=sys.stderr)
    if not specs:
        print("No material spec.json files found.")
        return 1 if errors else 0

    merged = merge_specs(specs)
    tex_count = len(merged.get("textures", []))
    mat_count = len(merged.get("materials", []))
    inst_count = len(merged.get("instances", []))

    t0 = time.monotonic()
    ok, output = run_creator(merged, args.validate_only)
    elapsed = time.monotonic() - t0

    if ok:
        mode = "validated" if args.validate_only else "imported"
        print(f"Batch {mode} in {elapsed:.1f}s: {len(specs)} spec(s), {tex_count} texture(s), "
              f"{mat_count} material(s), {inst_count} instance(s)")
        return 1 if errors else 0

    print(f"Batch failed ({elapsed:.1f}s):\n{output}", file=sys.stderr)
    if args.no_fallback:
        return 1

    print("Retrying per spec.json...", file=sys.stderr)
    failed = 0
    for entry in specs:
        single_ok, single_out = run_creator(entry["data"], args.validate_only)
        if not single_ok:
            failed += 1
            print(f"FAIL {entry['path']}:\n{single_out}", file=sys.stderr)
    return 1 if (failed or errors) else 0


if __name__ == "__main__":
    raise SystemExit(main())
