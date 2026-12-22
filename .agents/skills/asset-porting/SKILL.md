---
name: asset-porting
description: Port Unreal Engine static meshes, materials, material instances, and textures to HyperEngine and create engine assets.
---

# Porting UE Assets to HyperEngine

## 1. Export in Unreal Editor

You cannot run Unreal. Give the user the unified exporter `Script/AssetPorting/ue_export/export_assets.py`:

```python
import sys, importlib
sys.path.append(r"<repo>/Script/AssetPorting/ue_export")
import export_assets
importlib.reload(export_assets)
export_assets.export_selected()
```

- **Selected assets or folders**: `export_selected()` collects selected Content Browser assets and folders recursively, deduplicates overlaps, skips unsupported asset types without stopping the batch, and dispatches by type (`StaticMesh`, `Material`, `MaterialInstance`).
- **Explicit paths**: `export_assets.export_paths(["/Game/..."])` accepts both folder paths and asset paths.
- **Per-type modules** (if called directly): `export_static_meshes.py`, `export_material_graph.py`.

## 2. Export & Import Path Rules

All UE exports go under `<UEProject>/Saved/HyperEngineExports/`, mirroring full UE asset paths to prevent name collisions:

```text
Saved/HyperEngineExports/
  FunctionLibrary/                    # Shared translated material functions (Engine/..., Game/...)
  Materials/<Game|Engine>/.../<Name>/ # Root material + Instances/ + Textures/ + *.slang + spec.json
  StaticMeshes/<Game|Engine>/.../<Name>/ # mesh.glb + mesh.json
```

**Import destination mapping**: replace the leading `/Game/` or `/Engine/` prefix with `Project/` so the HyperEngine `Project/` directory mirrors the UE Content Browser layout directly (e.g. `/Game/Env/Props/SM_Rock` -> `Project/Env/Props/SM_Rock`).

## 3. Workflows by Asset Type

Read the matching reference before running or translating:

| Asset type | Reference | Key tools |
|---|---|---|
| Static Mesh | `references/static-mesh.md` | `Script/AssetPorting/mesh/batch_static_meshes.py`, `import_static_meshes.py` |
| Material + Textures | `references/material-graph.md` | `Script/AssetPorting/material/mgx.py` |
| Material Instance batch | `references/material-instances.md` | `Script/AssetPorting/material/batch_instances.py` |
| Export JSON format | `references/raw-format.md` | — |
| UE node -> Slang table | `references/node-translation.md` | — |

## 4. Shared Rules

- **AssetCreator**: always use Release `Build/Source/Tool/AssetCreator/Release/AssetCreator.exe` (spec format in `Source/Tool/AssetCreator/README.md`). If it is missing, ask the user to build the `AssetCreator` target — never build it yourself.
- **Validate first**: run `--validate` / `--validate-only` before writing assets.
- **Ask, do not guess**: never guess a graph from a screenshot or description, never silently downgrade an unsupported shading model or node, and report everything unverified (non-default switch permutations, shader compilation in Editor, handedness with non-zero angles, visual appearance).
