"""Export selected UE StaticMesh assets as GLB with their material dependencies.

Run inside Unreal Editor with the GLTF Exporter plugin enabled.
"""

import hashlib
import json
import struct
from pathlib import Path, PurePosixPath

import unreal


def _preserve_material_slots(path, slots, section_slots):
    data = path.read_bytes()
    if len(data) < 20:
        raise ValueError("Truncated GLB")
    magic, version, length, json_size, chunk_type = struct.unpack_from("<5I", data)
    if (magic != 0x46546C67 or version != 2 or length != len(data)
            or chunk_type != 0x4E4F534A or json_size > length - 20):
        raise ValueError("Invalid GLB JSON header")
    document = json.loads(data[20:20 + json_size])
    meshes = document.get("meshes", [])
    if len(meshes) != 1:
        raise ValueError("Expected exactly one glTF mesh")
    primitives = meshes[0].get("primitives", [])
    used_slots = sorted(set(section_slots))
    if any(index < 0 or index >= len(slots) for index in used_slots):
        raise ValueError("Invalid UE section material slot")
    if len(primitives) != len(used_slots):
        raise ValueError("Cannot match GLB primitives to UE material slots")

    source_materials = document.get("materials", [])
    gltf_materials = []
    rewritten_materials = []
    for primitive, slot_index in zip(primitives, used_slots):
        source_index = primitive.get("material")
        original = source_materials[source_index] if isinstance(source_index, int) and 0 <= source_index < len(source_materials) else {}
        rewritten_materials.append(dict(original))
        primitive["material"] = len(rewritten_materials) - 1
        gltf_materials.append(slots[slot_index]["material"])
    document["materials"] = rewritten_materials
    json_bytes = json.dumps(document, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    json_bytes += b" " * (-len(json_bytes) % 4)
    remainder = data[20 + json_size:]
    new_length = 20 + len(json_bytes) + len(remainder)
    path.write_bytes(struct.pack("<5I", magic, version, new_length, len(json_bytes), chunk_type) + json_bytes + remainder)
    return gltf_materials


def _export_assets(assets, output_directory=None, source_directory=None):
    if output_directory is None:
        output_directory = Path(unreal.Paths.project_saved_dir()).resolve() / "HyperEngineExports" / "StaticMeshes"
    output_directory = Path(output_directory).resolve()
    output_directory.mkdir(parents=True, exist_ok=True)

    subsystem = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.GLTFExportOptions()
    options.set_editor_property("export_uniform_scale", 0.01)
    options.set_editor_property("default_level_of_detail", 0)
    options.set_editor_property("export_source_model", False)
    options.set_editor_property("export_vertex_colors", True)
    options.set_editor_property("use_mesh_quantization", False)
    options.set_editor_property("export_proxy_materials", False)
    options.set_editor_property("use_importer_material_mapping", False)
    options.set_editor_property("bake_material_inputs", unreal.GLTFMaterialBakeMode.DISABLED)
    options.set_editor_property("texture_image_format", unreal.GLTFTextureImageFormat.NONE)

    results = []
    for item in assets:
        asset_path = str(item.package_name) if not isinstance(item, unreal.StaticMesh) else item.get_path_name()
        try:
            mesh = item if isinstance(item, unreal.StaticMesh) else item.get_asset()
            if not isinstance(mesh, unreal.StaticMesh):
                raise ValueError("UE could not load the StaticMesh")
            asset_path = mesh.get_path_name()
            package_path = PurePosixPath(asset_path.split(".", 1)[0])
            if source_directory:
                relative = package_path.relative_to(PurePosixPath(source_directory))
                export_dir = output_directory.joinpath(*relative.parts)
            else:
                export_dir = output_directory.joinpath(*package_path.parts[1:])
            manifest_path = export_dir / "mesh.json"
            glb_path = export_dir / "mesh.glb"
            if manifest_path.exists():
                previous = json.loads(manifest_path.read_text(encoding="utf-8"))
                if previous.get("asset") != asset_path:
                    raise ValueError("Export directory belongs to {}".format(previous.get("asset")))
            elif export_dir.exists() and any(export_dir.iterdir()):
                raise ValueError("Export directory exists without a mesh manifest")
            else:
                export_dir.mkdir(parents=True, exist_ok=True)
                manifest_path.write_text(json.dumps({
                    "format": "ue-static-mesh", "version": 1, "asset": asset_path,
                    "status": "exporting"
                }, ensure_ascii=False, indent=2), encoding="utf-8")
            exported = unreal.GLTFExporter.export_to_gltf(mesh, str(glb_path), options, set())
            if isinstance(exported, tuple):
                exported = exported[0]
            if not exported:
                raise RuntimeError("UE GLTFExporter returned failure")
            slots = []
            for index, slot in enumerate(mesh.get_editor_property("static_materials")):
                material = slot.get_editor_property("material_interface")
                slots.append({
                    "index": index,
                    "name": str(slot.get_editor_property("material_slot_name")),
                    "material": material.get_path_name() if material else None,
                })
            lod_count = subsystem.get_lod_count(mesh)
            if lod_count <= 0:
                raise ValueError("Static mesh has no LODs")
            raw = glb_path.read_bytes()
            if len(raw) < 20:
                raise ValueError("Truncated GLB")
            json_size = struct.unpack_from("<I", raw, 12)[0]
            glb = json.loads(raw[20:20 + json_size])
            if len(glb.get("meshes", [])) != 1:
                raise ValueError("Expected exactly one glTF mesh")
            primitive_count = len(glb["meshes"][0].get("primitives", []))
            candidates = []
            for lod in range(lod_count):
                section_slots = [
                    subsystem.get_lod_material_slot(mesh, lod, section)
                    for section in range(mesh.get_num_sections(lod))
                ]
                if len(set(section_slots)) == primitive_count:
                    candidates.append((lod, section_slots))
            if not candidates or len({tuple(sorted(set(slots))) for _, slots in candidates}) != 1:
                raise ValueError("Cannot uniquely determine GLB material slots across LODs")
            section_slots = candidates[0][1]
            gltf_materials = _preserve_material_slots(glb_path, slots, section_slots)
            metadata = {
                "format": "ue-static-mesh",
                "version": 1,
                "asset": asset_path,
                "source": "mesh.glb",
                "source_sha256": hashlib.sha256(glb_path.read_bytes()).hexdigest(),
                "lod_count": lod_count,
                "candidate_lods": [lod for lod, _ in candidates],
                "uv_channels": {str(lod): subsystem.get_num_uv_channels(mesh, lod) for lod, _ in candidates},
                "simple_collision_count": subsystem.get_simple_collision_count(mesh),
                "materials": slots,
                "section_material_slots": section_slots,
                "gltf_materials": gltf_materials,
            }
            manifest_path.write_text(
                json.dumps(metadata, ensure_ascii=False, indent=2), encoding="utf-8"
            )
            results.append({"asset": asset_path, "directory": str(export_dir), "success": True})
        except Exception as exc:
            results.append({"asset": asset_path, "success": False, "error": str(exc)})
            unreal.log_error("Static mesh export failed for {}: {}".format(asset_path, exc))
    unreal.log("Static mesh export: {} processed, {} succeeded".format(
        len(results), sum(result["success"] for result in results)
    ))
    return results


def _content_folder_path(folder):
    folder = str(folder).rstrip("/")
    if folder == "/All/Game" or folder.startswith("/All/Game/"):
        internal = folder[len("/All"):]
        if unreal.EditorAssetLibrary.does_directory_exist(internal):
            return internal
        raise ValueError("Content folder does not exist: " + internal)
    if not folder.startswith("/All/") and unreal.EditorAssetLibrary.does_directory_exist(folder):
        return folder
    item_path = unreal.ContentBrowserItemPathExtensions.set_path(
        unreal.ContentBrowserItemPath(), folder, unreal.ContentBrowserPathType.VIRTUAL
    )
    internal = str(unreal.ContentBrowserItemPathExtensions.get_internal_path(item_path))
    if internal in ("", "None") or not unreal.EditorAssetLibrary.does_directory_exist(internal):
        raise ValueError("Cannot resolve content browser folder: " + folder)
    return internal


def export_selected(output_directory=None):
    selected_assets = [
        item for item in unreal.EditorUtilityLibrary.get_selected_assets()
        if isinstance(item, unreal.StaticMesh)
    ]
    selected_folders = [_content_folder_path(path) for path in
                        unreal.EditorUtilityLibrary.get_selected_folder_paths()]
    if not selected_assets and not selected_folders:
        selected_folders = [_content_folder_path(path) for path in
                            unreal.EditorUtilityLibrary.get_selected_path_view_folder_paths()]

    folders = []
    for folder in sorted(set(selected_folders), key=lambda path: (len(path), path)):
        if not any(folder == parent or folder.startswith(parent + "/") for parent in folders):
            folders.append(folder)

    results = []
    for folder in folders:
        results.extend(export_directory(folder, output_directory))
    remaining_assets = [
        mesh for mesh in selected_assets
        if not any(mesh.get_path_name().startswith(folder + "/") for folder in folders)
    ]
    if remaining_assets:
        results.extend(_export_assets(remaining_assets, output_directory))
    if not folders and not selected_assets:
        unreal.log_warning("Select StaticMesh assets or a content folder to export.")
    return results


def export_directory(asset_directory, output_directory=None):
    """Recursively export StaticMesh assets under a UE content directory."""
    asset_directory = str(asset_directory).rstrip("/")
    parts = PurePosixPath(asset_directory).parts
    if not asset_directory.startswith("/") or ".." in parts or len(parts) < 2:
        raise ValueError("Expected an absolute UE content directory such as /Game/AssetsvilleTown")
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    asset_filter = unreal.ARFilter(
        package_paths=[asset_directory],
        class_paths=[unreal.StaticMesh.static_class().get_class_path_name()],
        recursive_paths=True,
        recursive_classes=True,
    )
    assets = registry.get_assets(asset_filter)
    if assets is None:
        raise RuntimeError("Asset registry could not enumerate " + asset_directory)
    unreal.log("Static mesh directory {}: {} assets found".format(asset_directory, len(assets)))
    if not assets:
        unreal.log_warning("No StaticMesh assets found under " + asset_directory)
    if output_directory is None:
        output_directory = Path(unreal.Paths.project_saved_dir()).resolve() / "HyperEngineExports" / "StaticMeshes"
        output_directory = output_directory.joinpath(*parts[1:])
    return _export_assets(assets, output_directory, asset_directory)


if __name__ == "__main__":
    export_selected()
