# Porting Material Instances

## When to use

- Exporting instances alongside a new root material: `export_assets.py` (or `export_material_graph.py`) places `Instances/*.json` inside the root material's export directory `<Saved>/HyperEngineExports/Materials/<Game|Engine>/.../<RootName>/`. `mgx.py scaffold` includes them automatically.
- Adding or updating instances for an **existing** template whose `<RootName>.slang` is already translated: use `batch_instances.py`.

## Constraints

- Every instance in `Instances/*.json` is parented to the **one** root `MaterialTemplate` (never a second template).
- Instance chains are flattened into overrides of the root material.
- HyperEngine can only override `blend`, `alphaCutoff`, and `doubleSided` on an instance. Any other enabled UE base-property override (`ShadingModel`, Dithered LOD, etc.) causes `scaffold` to fail — report it to the user.
- UE static-switch overrides become `bool` overrides; overrides of parameters dropped from the template are listed as ignored.
- If an instance or its override textures are missing from `Instances/`, ask the user to re-export it.

## Batch command

Run `--validate-only` first, then run the import:

```text
python Script/AssetPorting/material/batch_instances.py <material-export-dir> --validate-only
python Script/AssetPorting/material/batch_instances.py <material-export-dir>
```

- Uses Release `AssetCreator.exe` by default (if passing `--assetcreator`, verify the path contains `Release`, not `Debug`).
- Default `--on-exists skip` reuses assets from an interrupted batch; pass `--replace-textures` only when reimporting those textures is intended.
- Pass `--instance-dir <Project/...>` if instances should go to a different directory than the template.
