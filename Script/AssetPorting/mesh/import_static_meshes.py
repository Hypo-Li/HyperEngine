"""Import UE StaticMesh exports into project assets, resolving materials by asset name.

Validates and imports several meshes per AssetCreator run; a failing batch is retried
mesh by mesh so one bad export does not hide the rest.
"""

import argparse
import collections
import contextlib
import hashlib
import io
import json
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from batch_static_meshes import ASSET_CREATOR, find_material_assets, resolve_material

STATUS_PATTERN = re.compile(r"mesh '([^']+)': (created|skipped[^\n]*)")


def load_jobs(export_directory, asset_root, strip_prefix, material_map, material_assets):
    jobs, errors = [], []
    usage = collections.Counter()
    mapping = {}
    prefix = strip_prefix.strip("/")
    for manifest in sorted(export_directory.rglob("mesh.json")):
        try:
            data = json.loads(manifest.read_text(encoding="utf-8"))
            if data.get("format") != "ue-static-mesh" or data.get("version") != 1:
                raise ValueError("unsupported manifest")
            ue_asset = data["asset"].split(".", 1)[0].strip("/")
            if not ue_asset or ".." in ue_asset or "\\" in ue_asset:
                raise ValueError("invalid UE asset path")
            if prefix:
                relative = ue_asset[len(prefix) + 1:] if ue_asset.startswith(prefix + "/") else ue_asset
            elif asset_root.rstrip("/") == "Project" and ue_asset.startswith(("Game/", "Engine/")):
                relative = ue_asset.split("/", 1)[1]
            else:
                relative = ue_asset
            if not relative:
                raise ValueError("UE asset path is only the stripped prefix")
            source = (manifest.parent / data["source"]).resolve()
            if source.parent != manifest.parent.resolve() or not source.is_file():
                raise ValueError("GLB is missing or outside export directory")
            if hashlib.sha256(source.read_bytes()).hexdigest() != data["source_sha256"]:
                raise ValueError("GLB differs from its manifest; export it again")
            with contextlib.redirect_stdout(io.StringIO()):
                materials = [resolve_material(path, material_map, material_assets)
                             for path in data["gltf_materials"]]
            for path, target in zip(data["gltf_materials"], materials):
                usage[path] += 1
                mapping[path] = target
            jobs.append({"asset": asset_root.rstrip("/") + "/" + relative,
                         "source": str(source), "materials": materials, "onExists": "skip"})
        except (KeyError, OSError, ValueError, TypeError) as exc:
            errors.append("{}: {}".format(manifest, exc))
    return jobs, errors, usage, mapping


def run_creator(meshes, validate_only):
    with tempfile.TemporaryDirectory(prefix="ue_mesh_import_") as directory:
        spec = Path(directory) / "spec.json"
        spec.write_text(json.dumps({"meshes": meshes}, ensure_ascii=False, indent=2), encoding="utf-8")
        validate = subprocess.run([str(ASSET_CREATOR), str(spec), "--validate"],
                                  text=True, capture_output=True)
        if validate.returncode:
            return False, validate.stdout + validate.stderr
        if validate_only:
            return True, validate.stdout + validate.stderr
        result = subprocess.run([str(ASSET_CREATOR), str(spec)], text=True, capture_output=True)
        return result.returncode == 0, result.stdout + result.stderr


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export_directory", type=Path)
    parser.add_argument("--asset-root", default="Project",
                        help="Engine destination root, default Project (replaces UE Game/ or Engine/ prefix)")
    parser.add_argument("--strip-source-prefix", default="",
                        help="UE asset path prefix dropped before joining --asset-root, e.g. Game/AssetsvilleTown/Meshes")
    parser.add_argument("--material-map", type=Path,
                        help="Optional JSON object mapping UE material paths to engine asset paths")
    parser.add_argument("--batch-size", type=int, default=16)
    parser.add_argument("--validate-only", action="store_true")
    parser.add_argument("--report", type=Path, help="Write per-mesh results to this JSON file")
    args = parser.parse_args()
    if not ASSET_CREATOR.is_file():
        parser.error("Release AssetCreator not found at {}".format(ASSET_CREATOR))
    if not args.asset_root.rstrip("/").startswith(("Project", "Engine")) or ".." in args.asset_root:
        parser.error("--asset-root must be an Engine or Project asset path")
    if args.batch_size < 1:
        parser.error("--batch-size must be at least 1")
    material_map = json.loads(args.material_map.read_text(encoding="utf-8")) if args.material_map else {}
    if not isinstance(material_map, dict):
        parser.error("--material-map must contain a JSON object")

    jobs, errors, usage, mapping = load_jobs(args.export_directory, args.asset_root,
                                             args.strip_source_prefix, material_map,
                                             find_material_assets())
    if not jobs and not errors:
        parser.error("no mesh.json files found")
    print("{} mesh(es), {} distinct material(s), {} manifest error(s)".format(
        len(jobs), len(mapping), len(errors)), flush=True)
    for path, count in usage.most_common():
        print("  {:4d}  {} -> {}".format(
            count, path.rsplit("/", 1)[-1].split(".", 1)[0], mapping[path]), flush=True)
    for error in errors:
        print(error, flush=True)

    statuses = {job["asset"]: "pending" for job in jobs}

    def record(output):
        for asset, word in STATUS_PATTERN.findall(output):
            if asset in statuses:
                statuses[asset] = "created" if word == "created" else "skipped"

    failures = []
    started = time.monotonic()
    batches = [jobs[index:index + args.batch_size] for index in range(0, len(jobs), args.batch_size)]
    done = 0
    for number, batch in enumerate(batches, 1):
        ok, output = run_creator(batch, args.validate_only)
        record(output)
        if ok and args.validate_only:
            for job in batch:
                statuses[job["asset"]] = "valid"
        if not ok and len(batch) > 1:
            print("batch {}/{}: {} mesh(es) failed, retrying one by one".format(
                number, len(batches), len(batch)), flush=True)
            for job in batch:
                single_ok, single_output = run_creator([job], args.validate_only)
                record(single_output)
                if single_ok and args.validate_only:
                    statuses[job["asset"]] = "valid"
                elif not single_ok:
                    failures.append((job["asset"], single_output.strip()[-2000:]))
        elif not ok:
            failures.append((batch[0]["asset"], output.strip()[-2000:]))
        done += len(batch)
        print("[{}/{}] batch {}/{} {:.1f}s".format(
            done, len(jobs), number, len(batches), time.monotonic() - started), flush=True)

    counts = collections.Counter(statuses.values())
    print("\n{}: {} mesh(es) in {:.1f}s".format(
        args.asset_root, len(jobs), time.monotonic() - started))
    print("  created: {}".format(counts["created"]))
    print("  skipped: {}".format(counts["skipped"]))
    print("  validated: {}".format(counts["valid"]))
    print("  failed: {} (+{} manifest error(s))".format(len(failures), len(errors)))
    for asset, output in failures:
        print("FAILED {}\n{}".format(asset, output), flush=True)

    if args.report:
        args.report.write_text(json.dumps({
            "asset_root": args.asset_root,
            "mesh_count": len(jobs),
            "materials": mapping,
            "created": [asset for asset, status in statuses.items() if status == "created"],
            "skipped": [asset for asset, status in statuses.items() if status == "skipped"],
            "validated": [asset for asset, status in statuses.items() if status == "valid"],
            "failed": [asset for asset, _ in failures],
            "errors": errors,
        }, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    incomplete = counts["created"] + counts["skipped"] + counts["valid"] != len(jobs)
    return 1 if errors or failures or incomplete else 0


if __name__ == "__main__":
    raise SystemExit(main())
