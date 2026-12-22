"""Export the current Unreal Editor level's StaticMeshComponents into scene.json.

Each StaticMeshComponent (with its own world Transform and per-slot material overrides)
is exported as one entity entry under <UEProject>/Saved/HyperEngineExports/Scenes/<LevelName>/.
"""

from __future__ import annotations

import importlib
import json
import os
import shutil
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Set

import unreal

try:
    _SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
    if _SCRIPT_DIR not in sys.path:
        sys.path.insert(0, _SCRIPT_DIR)
except NameError:
    pass

export_assets = importlib.reload(importlib.import_module("export_assets"))


def _ue_transform_to_engine(transform: unreal.Transform) -> Dict[str, Any]:
    """Convert UE LH Z-up (cm) Transform to HyperEngine RH Z-up (m).

    Matches UE GLTFExporter (cm -> m, swap Y/Z) composed with HyperEngine's
    GLTFLoader::gltfToEngineAxis(x, -z, y):
      position: (0.01 * X, -0.01 * Y, 0.01 * Z)
      rotation: [W, -X, Y, -Z]
      scale:    [Sx, Sy, Sz]
    """
    loc = transform.translation
    quat = transform.rotation
    scale = transform.scale3d
    return {
        "position": [float(loc.x) * 0.01, -float(loc.y) * 0.01, float(loc.z) * 0.01],
        "rotation": [float(quat.w), -float(quat.x), float(quat.y), -float(quat.z)],
        "scale": [float(scale.x), float(scale.y), float(scale.z)],
    }


def _component_entity_name(actor: unreal.Actor, comp: unreal.StaticMeshComponent, index: int, suffix: str = "") -> str:
    actor_label = ""
    try:
        actor_label = actor.get_actor_label()
    except Exception:
        actor_label = actor.get_name()
    comp_name = comp.get_name()
    if comp_name == "StaticMeshComponent0":
        base = actor_label or comp_name
    else:
        base = f"{actor_label}_{comp_name}" if actor_label else comp_name
    return f"{base}{suffix}" if suffix else base


def _collect_override_materials(comp: unreal.StaticMeshComponent, mesh: unreal.StaticMesh) -> List[Optional[str]]:
    slot_count = int(comp.get_num_materials())
    overrides: List[Optional[str]] = []
    has_any_override = False
    for slot in range(slot_count):
        comp_mat = comp.get_material(slot)
        mesh_mat = mesh.get_material(slot)
        if comp_mat is not None and comp_mat != mesh_mat:
            overrides.append(comp_mat.get_path_name())
            has_any_override = True
        else:
            overrides.append(None)
    return overrides if has_any_override else []


def _safe_prop(obj: Any, names: Any, default: Any = None) -> Any:
    if isinstance(names, str):
        names = (names,)
    for name in names:
        try:
            return obj.get_editor_property(name)
        except Exception:
            continue
    return default


def _srgb_u8_to_linear(c: float) -> float:
    s = float(c) / 255.0
    return s / 12.92 if s <= 0.04045 else ((s + 0.055) / 1.055) ** 2.4


def _linear_color_list(color: Any) -> List[float]:
    if color is None:
        return [1.0, 1.0, 1.0]
    if isinstance(color, unreal.LinearColor):
        return [float(color.r), float(color.g), float(color.b)]
    if isinstance(color, unreal.Color):
        return [_srgb_u8_to_linear(color.r), _srgb_u8_to_linear(color.g), _srgb_u8_to_linear(color.b)]
    return [float(color.r), float(color.g), float(color.b)]


def _extract_mesh_collision(mesh: unreal.StaticMesh) -> Dict[str, Any]:
    body_setup = _safe_prop(mesh, "body_setup")
    if body_setup is None:
        return {"has_body_setup": False}

    trace_flag = _safe_prop(body_setup, "collision_trace_flag")
    agg_geom = _safe_prop(body_setup, "agg_geom")

    boxes = []
    spheres = []
    capsules = []
    convexes = []

    convexes_from_bridge = None
    if hasattr(unreal, "MaterialGraphExporter") and hasattr(unreal.MaterialGraphExporter, "get_static_mesh_collision_json"):
        try:
            bridge_res = unreal.MaterialGraphExporter.get_static_mesh_collision_json(mesh)
            if bridge_res.success and bridge_res.json:
                bridge_data = json.loads(bridge_res.json)
                convexes_from_bridge = bridge_data.get("convexes", [])
        except Exception:
            convexes_from_bridge = None

    if agg_geom is not None:
        for b in (_safe_prop(agg_geom, "box_elems") or []):
            center = _safe_prop(b, "center")
            rot = _safe_prop(b, "rotation")
            q = rot.quaternion() if rot is not None else unreal.Quat(0, 0, 0, 1)
            boxes.append({
                "center": [float(center.x) * 0.01, -float(center.y) * 0.01, float(center.z) * 0.01] if center else [0.0, 0.0, 0.0],
                "rotation": [float(q.w), -float(q.x), float(q.y), -float(q.z)],
                "size": [float(_safe_prop(b, "x", 0.0)) * 0.01, float(_safe_prop(b, "y", 0.0)) * 0.01, float(_safe_prop(b, "z", 0.0)) * 0.01],
            })
        for s in (_safe_prop(agg_geom, "sphere_elems") or []):
            center = _safe_prop(s, "center")
            spheres.append({
                "center": [float(center.x) * 0.01, -float(center.y) * 0.01, float(center.z) * 0.01] if center else [0.0, 0.0, 0.0],
                "radius": float(_safe_prop(s, "radius", 0.0)) * 0.01,
            })
        for c in (_safe_prop(agg_geom, "sphyl_elems") or []):
            center = _safe_prop(c, "center")
            rot = _safe_prop(c, "rotation")
            q = rot.quaternion() if rot is not None else unreal.Quat(0, 0, 0, 1)
            capsules.append({
                "center": [float(center.x) * 0.01, -float(center.y) * 0.01, float(center.z) * 0.01] if center else [0.0, 0.0, 0.0],
                "rotation": [float(q.w), -float(q.x), float(q.y), -float(q.z)],
                "radius": float(_safe_prop(c, "radius", 0.0)) * 0.01,
                "length": float(_safe_prop(c, "length", 0.0)) * 0.01,
            })
        if convexes_from_bridge is not None:
            for cv in convexes_from_bridge:
                verts = cv.get("vertices", [])
                convexes.append({"vertex_count": len(verts), "vertices": verts})
        else:
            for cv in (_safe_prop(agg_geom, "convex_elems") or []):
                verts = _safe_prop(cv, "vertex_data") or []
                convexes.append({"vertex_count": len(verts)})

    return {
        "has_body_setup": True,
        "collision_trace_flag": str(trace_flag) if trace_flag is not None else "CTF_UseDefault",
        "boxes": boxes,
        "spheres": spheres,
        "capsules": capsules,
        "convexes": convexes,
    }


def _extract_component_collision_state(comp: unreal.PrimitiveComponent) -> Dict[str, Any]:
    col_enabled = None
    try:
        col_enabled = str(comp.get_collision_enabled())
    except Exception:
        pass
    simulate_physics = False
    try:
        simulate_physics = bool(comp.is_simulating_physics())
    except Exception:
        body_instance = _safe_prop(comp, "body_instance")
        if body_instance is not None:
            simulate_physics = bool(_safe_prop(body_instance, ("simulate_physics", "b_simulate_physics"), False))
    return {
        "collision_enabled": col_enabled,
        "simulate_physics": simulate_physics,
        "generate_overlap_events": bool(_safe_prop(comp, ("generate_overlap_events", "b_generate_overlap_events"), False)),
    }


def _find_font_source_file(font: Any) -> Optional[Path]:
    if font is None:
        return None
    try:
        comp_font = _safe_prop(font, "composite_font")
        if comp_font is not None:
            def_tf = _safe_prop(comp_font, "default_typeface")
            if def_tf is not None:
                fonts_arr = _safe_prop(def_tf, "fonts") or []
                for tf_entry in fonts_arr:
                    font_data = _safe_prop(tf_entry, "font")
                    if font_data is not None and hasattr(font_data, "get_font_filename"):
                        fname = font_data.get_font_filename()
                        if fname and Path(fname).is_file():
                            return Path(fname)
    except Exception:
        pass
    try:
        import_data = _safe_prop(font, "asset_import_data")
        if import_data is not None and hasattr(import_data, "get_first_filename"):
            fname = import_data.get_first_filename()
            if fname and Path(fname).is_file():
                return Path(fname)
    except Exception:
        pass
    try:
        roboto = Path(unreal.Paths.engine_content_dir()) / "Slate" / "Fonts" / "Roboto-Regular.ttf"
        if roboto.is_file():
            return roboto
    except Exception:
        pass
    return None


def _is_editor_only(obj: Any) -> bool:
    for prop in ("is_editor_only_actor", "b_is_editor_only_actor", "is_editor_only", "b_is_editor_only"):
        try:
            return bool(obj.get_editor_property(prop))
        except Exception:
            continue
    return False


def _dependency_up_to_date(exports_root: Path, asset_path: str) -> bool:
    clean = asset_path.split(".", 1)[0].strip("/")
    if not clean:
        return False
    mesh_manifest = exports_root / "StaticMeshes" / clean / "mesh.json"
    mat_manifest = exports_root / "Materials" / clean / "Material.json"
    manifest = mesh_manifest if mesh_manifest.is_file() else (mat_manifest if mat_manifest.is_file() else None)
    if manifest is None:
        return False

    try:
        package_name = "/" + clean
        uasset_file = Path(unreal.PackageName.long_package_name_to_filename(package_name, ".uasset"))
        if uasset_file.is_file():
            return uasset_file.stat().st_mtime <= manifest.stat().st_mtime
    except Exception:
        pass
    return True


def export_current_level(
    export_dependencies: bool = True,
    skip_existing_dependencies: bool = True,
    include_ism: bool = True,
    output_directory: Optional[str] = None,
) -> Dict[str, Any]:
    """Export StaticMeshComponents from the current Editor level to scene.json.

    Args:
        export_dependencies: Also export referenced StaticMeshes and override Materials via export_assets.
        include_ism: Expand InstancedStaticMeshComponent / HierarchicalInstancedStaticMeshComponent instances.
        output_directory: Override output folder; defaults to Saved/HyperEngineExports/Scenes/<LevelName>.
    """
    editor_actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    unreal_editor_sub = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    world = unreal_editor_sub.get_editor_world()
    level_name = world.get_name() if world is not None else "UntitledScene"

    if output_directory is None:
        out_dir = Path(unreal.Paths.project_saved_dir()).resolve() / "HyperEngineExports" / "Scenes" / level_name
    else:
        out_dir = Path(output_directory).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    entities: List[Dict[str, Any]] = []
    directional_lights: List[Dict[str, Any]] = []
    sky_lights: List[Dict[str, Any]] = []
    atmospheres: List[Dict[str, Any]] = []
    text_renderers: List[Dict[str, Any]] = []
    fonts_out: Dict[str, Dict[str, Any]] = {}
    colliders: List[Dict[str, Any]] = []
    mesh_collisions: Dict[str, Dict[str, Any]] = {}
    referenced_asset_paths: Set[str] = set()

    actors = editor_actor_sub.get_all_level_actors()
    for actor in actors:
        if actor is None or _is_editor_only(actor):
            continue

        actor_label = ""
        try:
            actor_label = actor.get_actor_label()
        except Exception:
            actor_label = actor.get_name()

        components = actor.get_components_by_class(unreal.StaticMeshComponent)
        for comp_index, comp in enumerate(components):
            if comp is None or _is_editor_only(comp):
                continue
            mesh = comp.static_mesh
            if mesh is None:
                continue

            mesh_path = mesh.get_path_name()
            referenced_asset_paths.add(mesh_path)
            if mesh_path not in mesh_collisions:
                mesh_collisions[mesh_path] = _extract_mesh_collision(mesh)

            overrides = _collect_override_materials(comp, mesh)
            for slot in range(int(comp.get_num_materials())):
                slot_mat = comp.get_material(slot)
                if slot_mat is not None:
                    referenced_asset_paths.add(slot_mat.get_path_name())

            mobility = "static" if comp.mobility == unreal.ComponentMobility.STATIC else "dynamic"
            visible = bool(comp.is_visible() and not actor.is_hidden_ed())
            cast_shadow = bool(comp.cast_shadow)
            col_state = _extract_component_collision_state(comp)

            is_instanced = isinstance(comp, unreal.InstancedStaticMeshComponent)
            if is_instanced:
                if not include_ism:
                    continue
                instance_count = int(comp.get_instance_count())
                for inst_idx in range(instance_count):
                    xf = comp.get_instance_transform(inst_idx, world_space=True)
                    entry: Dict[str, Any] = {
                        "name": _component_entity_name(actor, comp, comp_index, f"_Inst{inst_idx}"),
                        "mesh": mesh_path,
                        "mobility": mobility,
                        "visible": visible,
                        "castShadow": cast_shadow,
                        "collision": col_state,
                        **_ue_transform_to_engine(xf),
                    }
                    if overrides:
                        entry["overrideMaterials"] = overrides
                    entities.append(entry)
            else:
                xf = comp.get_world_transform()
                entry = {
                    "name": _component_entity_name(actor, comp, comp_index),
                    "mesh": mesh_path,
                    "mobility": mobility,
                    "visible": visible,
                    "castShadow": cast_shadow,
                    "collision": col_state,
                    **_ue_transform_to_engine(xf),
                }
                if overrides:
                    entry["overrideMaterials"] = overrides
                entities.append(entry)

        for comp in actor.get_components_by_class(unreal.DirectionalLightComponent):
            if comp is None or _is_editor_only(comp):
                continue
            xf = comp.get_world_transform()
            directional_lights.append({
                "name": actor_label or comp.get_name(),
                **_ue_transform_to_engine(xf),
                "intensity": float(_safe_prop(comp, "intensity", 1.0)),
                "color": _linear_color_list(_safe_prop(comp, "light_color")),
                "use_temperature": bool(_safe_prop(comp, ("use_temperature", "b_use_temperature"), False)),
                "temperature": float(_safe_prop(comp, "temperature", 6500.0)),
                "cast_shadows": bool(_safe_prop(comp, ("cast_shadows", "b_cast_shadows"), True)),
                "affect_atmosphere": bool(_safe_prop(comp, ("used_as_atmosphere_sun_light", "atmosphere_sun_light"), True)),
                "atmosphere_sun_light_index": int(_safe_prop(comp, "atmosphere_sun_light_index", 0)),
            })

        for comp in actor.get_components_by_class(unreal.SkyLightComponent):
            if comp is None or _is_editor_only(comp):
                continue
            cubemap = _safe_prop(comp, "cubemap")
            sky_lights.append({
                "name": actor_label or comp.get_name(),
                "source_type": str(_safe_prop(comp, "source_type", "")),
                "real_time_capture": bool(_safe_prop(comp, ("real_time_capture", "b_real_time_capture"), False)),
                "intensity": float(_safe_prop(comp, "intensity", 1.0)),
                "color": _linear_color_list(_safe_prop(comp, "light_color")),
                "cubemap": cubemap.get_path_name() if cubemap is not None else None,
            })

        for comp in actor.get_components_by_class(unreal.SkyAtmosphereComponent):
            if comp is None or _is_editor_only(comp):
                continue
            atmospheres.append({
                "name": actor_label or comp.get_name(),
                "transform_mode": str(_safe_prop(comp, "transform_mode", "")),
                "bottom_radius": float(_safe_prop(comp, "bottom_radius", 6360.0)),
                "atmosphere_height": float(_safe_prop(comp, "atmosphere_height", 60.0)),
                "ground_albedo": _linear_color_list(_safe_prop(comp, "ground_albedo")),
                "rayleigh_scattering": _linear_color_list(_safe_prop(comp, "rayleigh_scattering")),
                "rayleigh_scattering_scale": float(_safe_prop(comp, "rayleigh_scattering_scale", 0.0331)),
                "rayleigh_exponential_distribution": float(_safe_prop(comp, "rayleigh_exponential_distribution", 8.0)),
                "mie_scattering": _linear_color_list(_safe_prop(comp, "mie_scattering")),
                "mie_scattering_scale": float(_safe_prop(comp, "mie_scattering_scale", 0.003996)),
                "mie_absorption": _linear_color_list(_safe_prop(comp, "mie_absorption")),
                "mie_absorption_scale": float(_safe_prop(comp, "mie_absorption_scale", 0.000444)),
                "mie_anisotropy": float(_safe_prop(comp, "mie_anisotropy", 0.8)),
                "mie_exponential_distribution": float(_safe_prop(comp, "mie_exponential_distribution", 1.2)),
                "other_absorption": _linear_color_list(_safe_prop(comp, "other_absorption")),
                "other_absorption_scale": float(_safe_prop(comp, "other_absorption_scale", 0.00065)),
                "sky_luminance_factor": _linear_color_list(_safe_prop(comp, "sky_luminance_factor")),
            })

        for comp in actor.get_components_by_class(unreal.TextRenderComponent):
            if comp is None or _is_editor_only(comp):
                continue
            xf = comp.get_world_transform()
            font_obj = _safe_prop(comp, "font")
            font_path = font_obj.get_path_name() if font_obj is not None else "/Engine/EngineFonts/Roboto.Roboto"
            if font_path not in fonts_out:
                src_file = _find_font_source_file(font_obj)
                rel_font = None
                if src_file is not None and src_file.is_file():
                    font_dir = out_dir / "Fonts"
                    font_dir.mkdir(parents=True, exist_ok=True)
                    font_stem = font_path.rsplit("/", 1)[-1].split(".", 1)[0]
                    dst_file = font_dir / f"{font_stem}{src_file.suffix}"
                    shutil.copy2(src_file, dst_file)
                    rel_font = f"Fonts/{dst_file.name}"
                fonts_out[font_path] = {"source": rel_font}

            h_align_raw = str(_safe_prop(comp, "horizontal_alignment", ""))
            h_align = "center" if "CENTER" in h_align_raw else ("right" if "RIGHT" in h_align_raw else "left")
            text_val = _safe_prop(comp, "text", "")
            text_mat = _safe_prop(comp, "text_material")
            text_mat_path = text_mat.get_path_name() if text_mat is not None else None
            if text_mat_path:
                referenced_asset_paths.add(text_mat_path)
            tr_entry: Dict[str, Any] = {
                "name": f"{actor_label}_{comp.get_name()}" if actor_label else comp.get_name(),
                **_ue_transform_to_engine(xf),
                "visible": bool(comp.is_visible() and not actor.is_hidden_ed()),
                "text": str(text_val),
                "font": font_path,
                "font_size": float(_safe_prop(comp, "world_size", 26.0)) * 0.01,
                "horizontal_alignment": h_align,
                "letter_spacing": float(_safe_prop(comp, "horiz_spacing_adjust", 0.0)) * 0.01,
                "line_spacing": 1.0 + float(_safe_prop(comp, "vert_spacing_adjust", 0.0)) * 0.01,
            }
            if text_mat_path:
                tr_entry["material"] = text_mat_path
            text_color = _safe_prop(comp, "text_render_color")
            if text_color is not None:
                tr_entry["color"] = _linear_color_list(text_color)
            text_renderers.append(tr_entry)

        for comp in actor.get_components_by_class(unreal.ShapeComponent):
            if comp is None or _is_editor_only(comp):
                continue
            if isinstance(comp, unreal.DrawSphereComponent):
                continue
            col_state = _extract_component_collision_state(comp)
            if col_state.get("collision_enabled") and "NO_COLLISION" in col_state["collision_enabled"]:
                continue
            xf = comp.get_world_transform()
            shape_entry: Dict[str, Any] = {
                "name": f"{actor_label}_{comp.get_name()}" if actor_label else comp.get_name(),
                "shape_class": type(comp).__name__,
                **_ue_transform_to_engine(xf),
                **col_state,
            }
            if isinstance(comp, unreal.BoxComponent):
                ext = _safe_prop(comp, "box_extent")
                shape_entry["half_extents"] = [float(ext.x) * 0.01, float(ext.y) * 0.01, float(ext.z) * 0.01] if ext else [0.5, 0.5, 0.5]
            elif isinstance(comp, unreal.SphereComponent):
                shape_entry["radius"] = float(_safe_prop(comp, "sphere_radius", 50.0)) * 0.01
            elif isinstance(comp, unreal.CapsuleComponent):
                shape_entry["radius"] = float(_safe_prop(comp, "capsule_radius", 22.0)) * 0.01
                shape_entry["half_height"] = float(_safe_prop(comp, "capsule_half_height", 44.0)) * 0.01
            colliders.append(shape_entry)

    scene_manifest = {
        "format": "ue-scene",
        "version": 1,
        "level": level_name,
        "entities": entities,
        "directional_lights": directional_lights,
        "sky_lights": sky_lights,
        "atmospheres": atmospheres,
        "text_renderers": text_renderers,
        "fonts": fonts_out,
        "colliders": colliders,
        "mesh_collisions": mesh_collisions,
        "referenced_assets": sorted(referenced_asset_paths),
    }

    scene_json_path = out_dir / "scene.json"
    scene_json_path.write_text(json.dumps(scene_manifest, ensure_ascii=False, indent=2), encoding="utf-8")

    summary: Dict[str, Any] = {
        "scene_json": str(scene_json_path),
        "entity_count": len(entities),
        "referenced_asset_count": len(referenced_asset_paths),
    }

    if export_dependencies and referenced_asset_paths:
        exports_root = Path(unreal.Paths.project_saved_dir()).resolve() / "HyperEngineExports"
        paths_to_export = sorted(referenced_asset_paths)
        if skip_existing_dependencies:
            paths_to_export = [p for p in paths_to_export if not _dependency_up_to_date(exports_root, p)]
        if paths_to_export:
            summary["dependencies"] = export_assets.export_paths(paths_to_export)

    unreal.log(
        f"[export_scene] Exported {len(entities)} entity(ies) and {len(referenced_asset_paths)} "
        f"referenced asset(s) to {scene_json_path}"
    )
    return summary


if __name__ == "__main__":
    export_current_level()
