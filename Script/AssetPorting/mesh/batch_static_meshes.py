"""Create AssetCreator jobs from UE StaticMesh exports."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile


REPO = Path(__file__).resolve().parents[3]
ASSET_CREATOR = REPO / "Build/Source/Tool/AssetCreator/Release/AssetCreator.exe"


def _is_material_asset(path):
    try:
        header = path.read_bytes()[:512]
    except OSError:
        return False
    return b"MaterialTemplate" in header or b"MaterialInstance" in header


def find_material_assets():
    assets = {}
    project_root = REPO / "Project/Asset"
    if project_root.is_dir():
        for file in project_root.rglob("*.asset"):
            if not _is_material_asset(file):
                continue
            relative = file.relative_to(project_root).with_suffix("").as_posix()
            assets.setdefault(file.stem.casefold(), []).append("Project/" + relative)
    engine_root = REPO / "Asset/Materials"
    if engine_root.is_dir():
        for file in engine_root.rglob("*.asset"):
            relative = file.relative_to(engine_root).with_suffix("").as_posix()
            assets.setdefault(file.stem.casefold(), []).append("Engine/Materials/" + relative)
    return assets


def resolve_material(ue_path, explicit, assets):
    if ue_path is None or ue_path == "/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial":
        return "Engine/Materials/WorldGridMaterial"
    if ue_path in explicit:
        return explicit[ue_path]
    name = ue_path.rsplit("/", 1)[-1].split(".", 1)[0]
    stem = re.sub(r"[^A-Za-z0-9_]", "_", name)
    candidates = assets.get(stem.casefold(), [])
    if len(candidates) != 1:
        raise ValueError("material {} has {} matching engine assets: {}".format(
            ue_path, len(candidates), ", ".join(candidates) or "none"))
    print("{} -> {} (matched by asset name)".format(ue_path, candidates[0]))
    return candidates[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export_directory", type=Path)
    parser.add_argument("--material-map", type=Path,
                        help="Optional JSON object mapping UE material paths to engine asset paths")
    parser.add_argument("--asset-root", default="Project",
                        help="Engine destination root, default Project (replaces UE Game/ or Engine/ prefix)")
    parser.add_argument("--validate-only", action="store_true")
    args = parser.parse_args()
    if not ASSET_CREATOR.is_file():
        parser.error("Release AssetCreator not found at {}".format(ASSET_CREATOR))
    asset_root = args.asset_root.rstrip("/")
    if not asset_root.startswith(("Project", "Engine")) or ".." in asset_root:
        parser.error("--asset-root must be an Engine or Project asset path")
    material_map = json.loads(args.material_map.read_text(encoding="utf-8")) if args.material_map else {}
    if not isinstance(material_map, dict):
        parser.error("--material-map must contain a JSON object")
    material_assets = find_material_assets()
    manifests = sorted(args.export_directory.rglob("mesh.json"))
    if not manifests:
        parser.error("no mesh.json files found")

    errors = []
    jobs = []
    for manifest in manifests:
        try:
            data = json.loads(manifest.read_text(encoding="utf-8"))
            if data.get("format") != "ue-static-mesh" or data.get("version") != 1:
                raise ValueError("unsupported manifest")
            source_asset = data["asset"].split(".", 1)[0].strip("/")
            if not source_asset or ".." in source_asset or "\\" in source_asset:
                raise ValueError("invalid UE asset path")
            source = (manifest.parent / data["source"]).resolve()
            if source.parent != manifest.parent.resolve() or not source.is_file():
                raise ValueError("GLB is missing or outside export directory")
            if hashlib.sha256(source.read_bytes()).hexdigest() != data["source_sha256"]:
                raise ValueError("GLB differs from its manifest; export it again")
            materials = []
            for ue_path in data["gltf_materials"]:
                target = resolve_material(ue_path, material_map, material_assets)
                if not isinstance(target, str) or not target:
                    raise ValueError("missing material mapping for {}".format(ue_path))
                materials.append(target)
            parts = [part for part in source_asset.split("/") if part]
            if asset_root == "Project" and parts and parts[0] in ("Game", "Engine"):
                parts = parts[1:]
            asset = asset_root + "/" + "/".join(parts)
            jobs.append((manifest, {"asset": asset, "source": str(source),
                                    "materials": materials, "onExists": "skip"}))
            print("{}: {} LOD(s), candidate LODs {}, UV channels {}, {} simple collision(s)".format(
                data["asset"], data["lod_count"], data.get("candidate_lods", [data.get("exported_lod", 0)]),
                data.get("uv_channels", data.get("uv_channels_lod0", "unknown")),
                data["simple_collision_count"]))
        except (KeyError, OSError, ValueError, TypeError) as exc:
            errors.append("{}: {}".format(manifest, exc))
    if errors:
        for error in errors:
            print(error)
        return 2

    status = 0
    with tempfile.TemporaryDirectory(prefix="ue_mesh_import_") as directory:
        for index, (manifest, mesh) in enumerate(jobs):
            spec = Path(directory) / (str(index) + ".json")
            spec.write_text(json.dumps({"meshes": [mesh]}, ensure_ascii=False, indent=2), encoding="utf-8")
            validate = subprocess.run([str(ASSET_CREATOR), str(spec), "--validate"], check=False)
            if validate.returncode:
                print("{}: validation failed".format(manifest))
                status = 1
                continue
            if not args.validate_only:
                result = subprocess.run([str(ASSET_CREATOR), str(spec)], check=False)
                if result.returncode:
                    print("{}: import failed".format(manifest))
                    status = 1
    return status


if __name__ == "__main__":
    raise SystemExit(main())
