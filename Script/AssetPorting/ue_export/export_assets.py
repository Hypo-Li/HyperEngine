"""Unified Unreal Editor entry point for exporting StaticMesh, Material, and MaterialInstance assets."""

from __future__ import annotations

import importlib
import os
import sys
from typing import Any, Dict, Iterable, List, Tuple

import unreal

try:
    _SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
    if _SCRIPT_DIR not in sys.path:
        sys.path.insert(0, _SCRIPT_DIR)
except NameError:
    pass

export_static_meshes = importlib.reload(importlib.import_module("export_static_meshes"))
export_material_graph = importlib.reload(importlib.import_module("export_material_graph"))


def _deduplicate_folders(raw_folders: Iterable[str]) -> List[str]:
    resolved = [export_static_meshes._content_folder_path(path) for path in raw_folders]
    folders: List[str] = []
    for folder in sorted(set(resolved), key=lambda path: (len(path), path)):
        if not any(folder == parent or folder.startswith(parent + "/") for parent in folders):
            folders.append(folder)
    return folders


def _assets_in_folder(folder: str) -> List[Any]:
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    asset_filter = unreal.ARFilter(package_paths=[folder], recursive_paths=True)
    found = registry.get_assets(asset_filter)
    if found is None:
        raise RuntimeError(f"Asset registry could not enumerate {folder}")
    return [asset_data.get_asset() for asset_data in found]


def _classify_assets(items: Iterable[Any]) -> Tuple[List[Any], List[Any], List[Any], List[str]]:
    meshes: List[Any] = []
    materials: List[Any] = []
    instances: List[Any] = []
    skipped: List[str] = []
    seen = set()

    for item in items:
        if item is None:
            continue
        path = item.get_path_name()
        if path in seen:
            continue
        seen.add(path)

        if isinstance(item, unreal.StaticMesh):
            meshes.append(item)
        elif isinstance(item, unreal.Material):
            materials.append(item)
        elif isinstance(item, unreal.MaterialInstance):
            instances.append(item)
        else:
            skipped.append(f"{path} ({type(item).__name__})")
    return meshes, materials, instances, skipped


def _export_items(items: Iterable[Any]) -> Dict[str, Any]:
    meshes, materials, instances, skipped = _classify_assets(items)
    summary: Dict[str, Any] = {
        "meshes": [],
        "materials": [],
        "skipped": skipped,
        "errors": [],
    }

    if meshes:
        summary["meshes"] = export_static_meshes._export_assets(meshes)

    if materials or instances:
        try:
            summary["materials"] = export_material_graph._export_batch(materials, instances, "")
        except Exception as exc:
            unreal.log_error(f"[export_assets] Material export failed: {exc}")
            summary["errors"].append(str(exc))

    for entry in skipped:
        unreal.log(f"[export_assets] Skipped unsupported asset: {entry}")

    mesh_ok = sum(1 for r in summary["meshes"] if r.get("success"))
    unreal.log(
        f"[export_assets] Done: {mesh_ok}/{len(meshes)} mesh(es), "
        f"{len(summary['materials'])} material root(s), "
        f"{len(skipped)} skipped, {len(summary['errors'])} error(s)"
    )
    return summary


def export_selected() -> Dict[str, Any]:
    """Export all selected Content Browser assets and folders."""
    selected_assets = list(unreal.EditorUtilityLibrary.get_selected_assets())
    raw_folders = list(unreal.EditorUtilityLibrary.get_selected_folder_paths())
    if not selected_assets and not raw_folders:
        raw_folders = list(unreal.EditorUtilityLibrary.get_selected_path_view_folder_paths())

    folders = _deduplicate_folders(raw_folders)
    items: List[Any] = []
    for folder in folders:
        items.extend(_assets_in_folder(folder))
    for asset in selected_assets:
        path = asset.get_path_name()
        if not any(path.startswith(folder + "/") for folder in folders):
            items.append(asset)

    if not items:
        unreal.log_warning("[export_assets] Select assets or content folders to export.")
        return {"meshes": [], "materials": [], "skipped": [], "errors": []}
    return _export_items(items)


def export_paths(paths: Iterable[str]) -> Dict[str, Any]:
    """Export explicit UE content directories or asset paths."""
    items: List[Any] = []
    for raw_path in paths:
        path = str(raw_path).rstrip("/")
        if unreal.EditorAssetLibrary.does_directory_exist(path):
            items.extend(_assets_in_folder(path))
        else:
            asset = unreal.EditorAssetLibrary.load_asset(path)
            if asset is None:
                unreal.log_warning(f"[export_assets] Asset or folder not found: {raw_path}")
                continue
            items.append(asset)
    return _export_items(items)


if __name__ == "__main__":
    export_selected()
