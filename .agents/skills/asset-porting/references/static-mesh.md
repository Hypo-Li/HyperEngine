# Porting Static Meshes

## Export behavior (`export_static_meshes.py`)

- Requires the UE GLTF Exporter plugin enabled.
- Exports `mesh.glb` and `mesh.json` into `<UEProject>/Saved/HyperEngineExports/StaticMeshes/<Game|Engine>/.../<MeshName>/`.
- Checks candidate LOD section material slots and preserves distinct slots in the GLB when the mapping is unambiguous.
- Records candidate LODs, source LOD count, UV channel counts, and simple collision count in `mesh.json`.
- **Limitations**: additional LODs, extra UV channels, and simple collisions are not imported into HyperEngine.

## Import (`batch_static_meshes.py` / `import_static_meshes.py`)

Both scripts scan existing HyperEngine material assets under `Project/Asset` (by reading `.asset` headers for `MaterialTemplate` / `MaterialInstance`) and `Asset/Materials` by asset name, and report missing or ambiguous matches. Port missing materials first using `references/material-graph.md`.

Default destination maps `/Game/...` and `/Engine/...` to `Project/...`. Run `--validate-only` first:

```text
python Script/AssetPorting/mesh/batch_static_meshes.py <export-directory> --validate-only
python Script/AssetPorting/mesh/batch_static_meshes.py <export-directory>
```

For faster multi-mesh batching with fallback to per-mesh retry on failure:

```text
python Script/AssetPorting/mesh/import_static_meshes.py <export-directory> --validate-only
python Script/AssetPorting/mesh/import_static_meshes.py <export-directory>
```

Optional flags:
- `--asset-root <Project/...>`: override the destination root (default `Project`).
- `--material-map <file.json>`: JSON object overriding material matches with explicit UE material object paths -> HyperEngine asset paths.

## Verification & reporting

- Both scripts use Release `AssetCreator.exe`, verify the GLB SHA-256 against `mesh.json`, and skip existing mesh assets (`onExists: "skip"`). Reimporting requires an explicit replacement policy.
- Report missing or ambiguous material mappings, exported LOD/UV/collision limitations, and remind the user that geometry, placement, material bindings, and visual appearance require verification against UE.
