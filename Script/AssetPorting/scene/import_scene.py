"""Import a UE scene.json export into a HyperEngine Scene .asset via AssetCreator.

Assumes referenced StaticMeshes and override Materials have already been imported into
Project/Asset/ (or are mapped via --material-map).
"""

import argparse
import json
import math
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "mesh"))
from batch_static_meshes import ASSET_CREATOR, find_material_assets, resolve_material


def map_ue_mesh_path(ue_path: str, asset_root: str, strip_prefix: str) -> str:
    clean = ue_path.split(".", 1)[0].strip("/")
    if not clean or ".." in clean or "\\" in clean:
        raise ValueError(f"invalid UE asset path: {ue_path}")
    prefix = strip_prefix.strip("/")
    if prefix:
        relative = clean[len(prefix) + 1:] if clean.startswith(prefix + "/") else clean
    elif asset_root.rstrip("/") == "Project" and clean.startswith(("Game/", "Engine/")):
        relative = clean.split("/", 1)[1]
    else:
        relative = clean
    if not relative:
        raise ValueError(f"UE asset path is only the stripped prefix: {ue_path}")
    return asset_root.rstrip("/") + "/" + relative


def resolve_scene_material(
    ue_path: str,
    material_map: dict,
    material_assets: dict,
    prefer_prefix: str,
) -> str:
    if ue_path in material_map:
        return material_map[ue_path]
    if prefer_prefix:
        mat_name = ue_path.rsplit("/", 1)[-1].split(".", 1)[0]
        stem = re.sub(r"[^A-Za-z0-9_]", "_", mat_name)
        preferred = prefer_prefix.rstrip("/") + "/" + mat_name
        candidates = material_assets.get(stem.casefold(), [])
        if preferred in candidates:
            return preferred
        prefixed = [c for c in candidates if c.startswith(prefer_prefix.rstrip("/") + "/")]
        if len(prefixed) == 1:
            return prefixed[0]
    return resolve_material(ue_path, material_map, material_assets)


def _quat_mul(a: list[float], b: list[float]) -> list[float]:
    aw, ax, ay, az = a
    bw, bx, by, bz = b
    return [
        aw * bw - ax * bx - ay * by - az * bz,
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
    ]


def _build_mesh_colliders(
    ue_mesh: str,
    engine_mesh: str,
    col_state: dict,
    mesh_collisions: dict,
    mobility: str,
    collision_dir: str,
    on_exists: str,
    convex_hull_specs: dict[str, dict],
    compound_specs: dict[str, dict],
    warned_convex_meshes: set[str],
) -> list[dict]:
    col_enabled = col_state.get("collision_enabled") or ""
    if "NO_COLLISION" in col_enabled:
        return []
    info = mesh_collisions.get(ue_mesh)
    if not info or not info.get("has_body_setup"):
        return []

    is_trigger = bool(col_state.get("generate_overlap_events", False))
    simulate = bool(col_state.get("simulate_physics", False))
    motion_type = "dynamic" if simulate else ("static" if mobility == "static" else "kinematic")

    trace_flag = info.get("collision_trace_flag", "")
    if "CTF_USE_COMPLEX_AS_SIMPLE" in trace_flag:
        return [{
            "kind": "mesh",
            "mesh": engine_mesh,
            "motionType": "static" if motion_type == "dynamic" else motion_type,
            "isTrigger": is_trigger,
        }]

    boxes = info.get("boxes", [])
    spheres = info.get("spheres", [])
    capsules = info.get("capsules", [])
    raw_convexes = info.get("convexes", [])
    valid_convexes = [cv for cv in raw_convexes if len(cv.get("vertices", [])) >= 4]

    if raw_convexes and not valid_convexes and not boxes and not spheres and not capsules:
        if ue_mesh not in warned_convex_meshes:
            warned_convex_meshes.add(ue_mesh)
            print(
                f"WARNING: {ue_mesh} only has ConvexElems ({len(raw_convexes)} hull(s)); "
                "convex vertex data is not exposed in UE Python, skipping collider.",
                file=sys.stderr,
            )
        return []

    total_shapes = len(boxes) + len(spheres) + len(capsules) + len(valid_convexes)
    if total_shapes == 0:
        return []

    mesh_stem = ue_mesh.rsplit("/", 1)[-1].split(".", 1)[0]
    col_root = collision_dir.rstrip("/")

    hull_assets = []
    for idx, cv in enumerate(valid_convexes):
        hull_asset = f"{col_root}/CH_{mesh_stem}_{idx}"
        if hull_asset not in convex_hull_specs:
            convex_hull_specs[hull_asset] = {
                "asset": hull_asset,
                "points": cv["vertices"],
                "onExists": on_exists,
            }
        hull_assets.append(hull_asset)

    if total_shapes == 1 and len(hull_assets) == 1:
        return [{
            "kind": "convex_hull",
            "convexHull": hull_assets[0],
            "motionType": motion_type,
            "isTrigger": is_trigger,
        }]

    if len(hull_assets) > 0:
        compound_asset = f"{col_root}/CC_{mesh_stem}"
        if compound_asset not in compound_specs:
            compound_entry: dict = {"asset": compound_asset, "onExists": on_exists}
            if boxes:
                compound_entry["boxes"] = [
                    {
                        "halfExtent": [b["size"][0] * 0.5, b["size"][1] * 0.5, b["size"][2] * 0.5],
                        "localPosition": b.get("center", [0.0, 0.0, 0.0]),
                        "localRotation": b.get("rotation", [1.0, 0.0, 0.0, 0.0]),
                    }
                    for b in boxes
                ]
            if spheres:
                compound_entry["spheres"] = [
                    {
                        "radius": s.get("radius", 0.5),
                        "localPosition": s.get("center", [0.0, 0.0, 0.0]),
                    }
                    for s in spheres
                ]
            if capsules:
                compound_entry["capsules"] = [
                    {
                        "radius": c.get("radius", 0.5),
                        "halfHeight": c.get("length", 1.0) * 0.5,
                        "localPosition": c.get("center", [0.0, 0.0, 0.0]),
                        "localRotation": c.get("rotation", [1.0, 0.0, 0.0, 0.0]),
                    }
                    for c in capsules
                ]
            compound_entry["convexHulls"] = [{"convexHull": h} for h in hull_assets]
            compound_specs[compound_asset] = compound_entry
        return [{
            "kind": "compound",
            "compoundCollision": compound_asset,
            "motionType": motion_type,
            "isTrigger": is_trigger,
        }]

    result = []
    for box in boxes:
        sz = box.get("size", [1.0, 1.0, 1.0])
        result.append({
            "kind": "box",
            "center": box.get("center", [0.0, 0.0, 0.0]),
            "halfExtent": [sz[0] * 0.5, sz[1] * 0.5, sz[2] * 0.5],
            "motionType": motion_type,
            "isTrigger": is_trigger,
        })
    for sph in spheres:
        result.append({
            "kind": "sphere",
            "center": sph.get("center", [0.0, 0.0, 0.0]),
            "radius": sph.get("radius", 0.5),
            "motionType": motion_type,
            "isTrigger": is_trigger,
        })
    for cap in capsules:
        result.append({
            "kind": "capsule",
            "center": cap.get("center", [0.0, 0.0, 0.0]),
            "radius": cap.get("radius", 0.5),
            "halfHeight": cap.get("length", 1.0) * 0.5,
            "motionType": motion_type,
            "isTrigger": is_trigger,
        })
    return result


def build_scene_spec(
    scene_json_path: Path,
    scene_asset: str,
    asset_root: str,
    strip_prefix: str,
    material_map: dict,
    on_exists: str,
    exclude_meshes: tuple = (),
    prefer_material_prefix: str = "",
    collision_dir: str = "",
    include_colliders: bool = True,
) -> dict:
    data = json.loads(scene_json_path.read_text(encoding="utf-8"))
    if data.get("format") != "ue-scene" or data.get("version") != 1:
        raise ValueError("unsupported scene.json manifest (expected format='ue-scene', version=1)")

    material_assets = find_material_assets()
    mesh_collisions = data.get("mesh_collisions", {})
    warned_convex_meshes: set[str] = set()
    convex_hull_specs: dict[str, dict] = {}
    compound_specs: dict[str, dict] = {}
    resolved_collision_dir = collision_dir or (scene_asset.rsplit("/", 1)[0].rsplit("/", 1)[0] + "/Collisions")
    resolved_font_dir = scene_asset.rsplit("/", 1)[0].rsplit("/", 1)[0] + "/Fonts"
    font_specs: dict[str, dict] = {}
    text_instance_specs: dict[str, dict] = {}
    exports_root = scene_json_path.parent.parent.parent
    entities_out = []
    for index, raw_entity in enumerate(data.get("entities", [])):
        ue_mesh = raw_entity.get("mesh", "")
        if ue_mesh and any(ex in ue_mesh for ex in exclude_meshes):
            continue
        mobility = raw_entity.get("mobility", "static")
        entity = {
            "name": raw_entity["name"],
            "position": raw_entity.get("position", [0.0, 0.0, 0.0]),
            "rotation": raw_entity.get("rotation", [1.0, 0.0, 0.0, 0.0]),
            "scale": raw_entity.get("scale", [1.0, 1.0, 1.0]),
            "mobility": mobility,
            "visible": raw_entity.get("visible", True),
        }
        if "castShadow" in raw_entity:
            entity["castShadow"] = bool(raw_entity["castShadow"])
        if "receiveDecals" in raw_entity:
            entity["receiveDecals"] = bool(raw_entity["receiveDecals"])
        if "parent" in raw_entity and raw_entity["parent"] is not None:
            entity["parent"] = raw_entity["parent"]

        if ue_mesh:
            engine_mesh = map_ue_mesh_path(ue_mesh, asset_root, strip_prefix)
            entity["mesh"] = engine_mesh
            if include_colliders:
                colliders = _build_mesh_colliders(
                    ue_mesh,
                    engine_mesh,
                    raw_entity.get("collision", {}),
                    mesh_collisions,
                    mobility,
                    resolved_collision_dir,
                    on_exists,
                    convex_hull_specs,
                    compound_specs,
                    warned_convex_meshes,
                )
                if colliders:
                    entity["colliders"] = colliders

        raw_overrides = raw_entity.get("overrideMaterials")
        if raw_overrides:
            resolved_overrides = []
            for slot, mat_path in enumerate(raw_overrides):
                if not mat_path:
                    resolved_overrides.append(None)
                else:
                    try:
                        resolved_overrides.append(
                            resolve_scene_material(mat_path, material_map, material_assets, prefer_material_prefix)
                        )
                    except Exception as exc:
                        raise ValueError(f"entity[{index}] '{entity['name']}' slot {slot}: {exc}") from exc
            entity["overrideMaterials"] = resolved_overrides

        entities_out.append(entity)

    # Align UE DirectionalLight (+X forward) to HyperEngine DirectionalLight (-Z = -up):
    # rotate -90 deg around +Y so local -Z maps to +X.
    s = math.sqrt(0.5)
    light_align_q = [s, 0.0, -s, 0.0]
    for dl in data.get("directional_lights", []):
        entities_out.append({
            "name": dl.get("name", "DirectionalLight"),
            "position": dl.get("position", [0.0, 0.0, 0.0]),
            "rotation": _quat_mul(dl.get("rotation", [1.0, 0.0, 0.0, 0.0]), light_align_q),
            "scale": [1.0, 1.0, 1.0],
            "mobility": "dynamic",
            "directionalLight": {
                "intensity": dl.get("intensity", 6.0),
                "color": dl.get("color", [1.0, 1.0, 1.0]),
                "useTemperature": dl.get("use_temperature", False),
                "temperature": dl.get("temperature", 6500.0),
                "castShadows": dl.get("cast_shadows", True),
                "affectAtmosphere": dl.get("affect_atmosphere", True),
                "atmosphereSunLightIndex": dl.get("atmosphere_sun_light_index", 0),
            },
        })

    for sl in data.get("sky_lights", []):
        entities_out.append({
            "name": sl.get("name", "SkyLight"),
            "skyLight": {
                "source": "captured_sky",
                "realTimeCapture": sl.get("real_time_capture", False),
                "intensity": sl.get("intensity", 1.0),
                "color": sl.get("color", [1.0, 1.0, 1.0]),
            },
        })

    for atmo in data.get("atmospheres", []):
        mode_raw = atmo.get("transform_mode", "")
        transform_mode = (
            "origin_at_planet_center" if "CENTER" in mode_raw else "origin_at_planet_top"
        )
        entities_out.append({
            "name": atmo.get("name", "Atmosphere"),
            "atmosphere": {
                "transformMode": transform_mode,
                "groundAlbedo": atmo.get("ground_albedo", [0.4, 0.4, 0.4]),
                "groundRadiusKm": atmo.get("bottom_radius", 6360.0),
                "atmosphereHeightKm": atmo.get("atmosphere_height", 60.0),
                "rayleighScattering": atmo.get("rayleigh_scattering", [0.175287, 0.409607, 1.0]),
                "rayleighScatteringScale": atmo.get("rayleigh_scattering_scale", 0.0331),
                "rayleighScaleHeight": atmo.get("rayleigh_exponential_distribution", 8.0),
                "mieScattering": atmo.get("mie_scattering", [1.0, 1.0, 1.0]),
                "mieScatteringScale": atmo.get("mie_scattering_scale", 0.003996),
                "mieAbsorption": atmo.get("mie_absorption", [1.0, 1.0, 1.0]),
                "mieAbsorptionScale": atmo.get("mie_absorption_scale", 0.000444),
                "mieAnisotropy": atmo.get("mie_anisotropy", 0.8),
                "mieScaleHeight": atmo.get("mie_exponential_distribution", 1.2),
                "ozoneAbsorption": atmo.get("other_absorption", [0.345561, 1.0, 0.045189]),
                "ozoneAbsorptionScale": atmo.get("other_absorption_scale", 0.001881),
            },
        })

    # Align UE TextRenderComponent (+X facing) to HyperEngine TextRenderer (-Y facing):
    # rotate +90 deg around +Z so local -Y maps to +X.
    text_align_q = [s, 0.0, 0.0, s]
    raw_fonts = data.get("fonts", {})
    for tr in data.get("text_renderers", []):
        ue_font = tr.get("font", "/Engine/EngineFonts/Roboto.Roboto")
        font_stem = ue_font.rsplit("/", 1)[-1].split(".", 1)[0]
        font_asset = f"{resolved_font_dir}/{font_stem}"
        font_info = raw_fonts.get(ue_font, {})
        rel_font_src = font_info.get("source")
        if font_asset not in font_specs:
            if rel_font_src:
                abs_font_src = (scene_json_path.parent / rel_font_src).resolve()
                if abs_font_src.is_file():
                    font_specs[font_asset] = {
                        "asset": font_asset,
                        "source": str(abs_font_src),
                        "sdfType": "msdf",
                        "onExists": "skip",
                    }
        tr_mat = "Engine/FontMat"
        ue_tr_mat = tr.get("material")
        if ue_tr_mat:
            try:
                tr_mat = resolve_scene_material(ue_tr_mat, material_map, material_assets, prefer_material_prefix)
            except Exception as exc:
                print(f"Warning: textRenderer '{tr.get('name', 'TextRenderer')}' material '{ue_tr_mat}' not resolved ({exc}), falling back to Engine/FontMat", file=sys.stderr)
        if tr_mat != "Engine/FontMat":
            font_param_name = "Font"
            if ue_tr_mat:
                clean_mat = ue_tr_mat.split(".", 1)[0].lstrip("/")
                mat_spec_path = exports_root / "Materials" / clean_mat / "spec.json"
                if mat_spec_path.is_file():
                    try:
                        mat_spec = json.loads(mat_spec_path.read_text(encoding="utf-8"))
                        for p in mat_spec.get("materials", [{}])[0].get("parameters", []):
                            if p.get("type") == "font":
                                font_param_name = p["name"]
                                break
                    except Exception:
                        pass
            inst_asset = f"{tr_mat}_{font_stem}"
            if inst_asset not in text_instance_specs:
                text_instance_specs[inst_asset] = {
                    "asset": inst_asset,
                    "parent": tr_mat,
                    "parameters": [{"name": font_param_name, "type": "font", "font": font_asset}],
                    "onExists": on_exists,
                }
            tr_mat = inst_asset
        tr_spec: dict = {
            "font": font_asset,
            "material": tr_mat,
            "text": tr.get("text", ""),
            "fontSize": tr.get("font_size", 0.26),
            "horizontalAlignment": tr.get("horizontal_alignment", "left"),
            "letterSpacing": tr.get("letter_spacing", 0.0),
            "lineSpacing": tr.get("line_spacing", 1.0),
        }
        entities_out.append({
            "name": tr.get("name", "TextRenderer"),
            "position": tr.get("position", [0.0, 0.0, 0.0]),
            "rotation": _quat_mul(tr.get("rotation", [1.0, 0.0, 0.0, 0.0]), text_align_q),
            "scale": tr.get("scale", [1.0, 1.0, 1.0]),
            "visible": tr.get("visible", True),
            "textRenderer": tr_spec,
        })

    for col in (data.get("colliders", []) if include_colliders else ()):
        col_enabled = col.get("collision_enabled") or ""
        if "NO_COLLISION" in col_enabled:
            continue
        shape_cls = col.get("shape_class", "")
        is_trigger = bool(col.get("generate_overlap_events", False))
        motion_type = "dynamic" if col.get("simulate_physics", False) else "static"
        col_spec = {"motionType": motion_type, "isTrigger": is_trigger}
        if shape_cls == "BoxComponent":
            col_spec["kind"] = "box"
            col_spec["halfExtent"] = col.get("half_extents", [0.5, 0.5, 0.5])
        elif shape_cls == "SphereComponent":
            col_spec["kind"] = "sphere"
            col_spec["radius"] = col.get("radius", 0.5)
        elif shape_cls == "CapsuleComponent":
            col_spec["kind"] = "capsule"
            col_spec["radius"] = col.get("radius", 0.22)
            col_spec["halfHeight"] = col.get("half_height", 0.44)
        else:
            continue
        entities_out.append({
            "name": col.get("name", "Collider"),
            "position": col.get("position", [0.0, 0.0, 0.0]),
            "rotation": col.get("rotation", [1.0, 0.0, 0.0, 0.0]),
            "scale": col.get("scale", [1.0, 1.0, 1.0]),
            "colliders": [col_spec],
        })

    spec_out: dict = {
        "scenes": [
            {
                "asset": scene_asset,
                "entities": entities_out,
                "onExists": on_exists,
            }
        ]
    }
    if font_specs:
        spec_out["fonts"] = list(font_specs.values())
    if text_instance_specs:
        spec_out["instances"] = list(text_instance_specs.values())
    if convex_hull_specs:
        spec_out["convexHulls"] = list(convex_hull_specs.values())
    if compound_specs:
        spec_out["compoundCollisions"] = list(compound_specs.values())
    return spec_out


def run_creator(spec_data: dict, validate_only: bool) -> int:
    with tempfile.TemporaryDirectory(prefix="ue_scene_import_") as directory:
        spec_path = Path(directory) / "spec.json"
        spec_path.write_text(json.dumps(spec_data, ensure_ascii=False, indent=2), encoding="utf-8")

        validate = subprocess.run([str(ASSET_CREATOR), str(spec_path), "--validate"], text=True, capture_output=True)
        if validate.stdout:
            print(validate.stdout, end="")
        if validate.stderr:
            print(validate.stderr, end="", file=sys.stderr)
        if validate.returncode != 0 or validate_only:
            return validate.returncode

        result = subprocess.run([str(ASSET_CREATOR), str(spec_path)], text=True, capture_output=True)
        if result.stdout:
            print(result.stdout, end="")
        if result.stderr:
            print(result.stderr, end="", file=sys.stderr)
        return result.returncode


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene_json", type=Path, help="Path to scene.json exported from Unreal")
    parser.add_argument("--scene-asset", default="", help="Destination Scene asset path, e.g. Project/Scenes/MyLevel")
    parser.add_argument("--asset-root", default="Project",
                        help="Destination root for UE Game/ or Engine/ mesh paths (default: Project)")
    parser.add_argument("--strip-source-prefix", default="",
                        help="UE asset path prefix dropped before joining --asset-root")
    parser.add_argument("--material-map", type=Path,
                        help="Optional JSON object mapping UE material paths to engine asset paths")
    parser.add_argument("--on-exists", choices=("error", "skip", "replace"), default="replace")
    parser.add_argument("--exclude-mesh", action="append", default=[],
                        help="Substring of UE mesh path to skip (can be specified multiple times)")
    parser.add_argument("--prefer-material-prefix", default="",
                        help="Preferred material asset directory prefix when multiple assets share a name")
    parser.add_argument("--collision-dir", default="",
                        help="Destination directory for generated ConvexHull/CompoundCollision assets")
    parser.add_argument("--no-colliders", action="store_true",
                        help="Skip generating mesh colliders and standalone collider components")
    parser.add_argument("--validate-only", action="store_true")
    args = parser.parse_args()

    if not ASSET_CREATOR.is_file():
        parser.error(f"Release AssetCreator not found at {ASSET_CREATOR}")
    if not args.scene_json.is_file():
        parser.error(f"scene.json not found: {args.scene_json}")

    material_map = json.loads(args.material_map.read_text(encoding="utf-8")) if args.material_map else {}
    if not isinstance(material_map, dict):
        parser.error("--material-map must contain a JSON object")

    scene_data = json.loads(args.scene_json.read_text(encoding="utf-8"))
    level_name = scene_data.get("level") or args.scene_json.parent.name or "ImportedScene"
    scene_asset = args.scene_asset or f"{args.asset_root.rstrip('/')}/Scenes/{level_name}"

    spec = build_scene_spec(
        args.scene_json,
        scene_asset,
        args.asset_root,
        args.strip_source_prefix,
        material_map,
        args.on_exists,
        tuple(args.exclude_mesh),
        args.prefer_material_prefix,
        args.collision_dir,
        include_colliders=not args.no_colliders,
    )
    return run_creator(spec, args.validate_only)


if __name__ == "__main__":
    raise SystemExit(main())
