# Porting a UE Material Graph to HyperEngine

A HyperEngine material is one function, `void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)`, plus a parameter list. Porting means turning a UE node graph into that function and creating the assets with `mgx.py` and `AssetCreator.exe` — a `MaterialTemplate`, the textures it uses, and one `MaterialInstance` per UE Material Instance. Nothing is pasted into the editor and no C++ is generated.

## Tools & Export Layout

- `Script/AssetPorting/material/mgx.py`: `plan`, `audit`, `functions`, `lower`, `emit`, `trace`, `scaffold`, `lint-rules` (documented in `Script/AssetPorting/material/README.md`).
- `Build/Source/Tool/AssetCreator/Release/AssetCreator.exe`: imports textures and writes template/instance assets from `spec.json`.

A re-export replaces only exporter-owned files (`Material.json`, `manifest.json`, `Functions/*.json`, `*.hlsl`); your own `.slang` and `spec.json` files next to them are preserved.

## Workflow

1. **Export in Unreal** (via `export_assets.py` or `export_material_graph.py`).
   `export_material_graph.export_material("/Game/.../M_X", instances=["/Game/.../MI_A"])` exports a single root; `export_material_instances([...])` finds the root material automatically. `Instances/` and `Textures/` are kept across calls.

2. **Start with `mgx plan`, gate on `mgx audit`.**
   ```text
   python Script/AssetPorting/material/mgx.py plan <export dir>
   python Script/AssetPorting/material/mgx.py audit <export dir>
   ```
   - Plain expression nodes with no rule (`Abs`, `Max`, `Floor`, `CrossProduct`, `VertexNormalWS`, ...) appear only as `generic-node` info (`--verbose`); translate them from their name and pins.
   - `unruled-prop` or `unresolved-implicit-default` is an error (`scaffold` refuses to run).
   - `unknown-node-live`: translate using `references/node-translation.md`; if clear, add a rule to `Script/AssetPorting/material/rules/nodes.json` with pin/property names from raw data, otherwise ask.
   - `unsupported-live`, `unserialized-live`, structural errors: stop and report, never downgrade silently.
   - Warnings (`valuetype-missing`, `hlsl-missing`, `group-approx`, `function-instance`): note them as context.

3. **Read the contract and decide material settings.**
   Read `Shader/Common/MaterialIO.slang` fresh every time. Shading model (`Unlit`, `Standard`, `Clear_Coat`, `Sheen`, or `From_Material` only when UE drives the pin with an expression) is template-level. Unmatched UE shading models (Subsurface, Hair, Eye, ...) are the user's decision, not a silent `Standard`.

4. **List parameters.**
   `python Script/AssetPorting/material/mgx.py scaffold <export dir>` (without `--source`) prints every parameter with its shader name (non-identifier characters removed: `Logo?` -> `Logo`, `Base Texture` -> `BaseTexture`), type, group, and texture channels read. A texture parameter `Name` is `NameTexture` / `NameSampler`; a plain `TextureSample` is named after its asset unless renamed with `--private-name`.

5. **Understand the graph: `mgx lower` first, `mgx trace` for questions.**
   `python Script/AssetPorting/material/mgx.py lower <export dir>` writes `lowered/Material.txt` and `lowered/Functions/<name>.txt` in dependency order with unconnected pins resolved. Constant switches are resolved; static switches keep both branches unless folded with `--set "Logo?=true"` or `--defaults`.
   `python Script/AssetPorting/material/mgx.py trace <export dir> --target BaseColor` prints the dependency tree (use `--graph <FunctionName>` for material functions, `--defaults` for the compiled `pixel.hlsl` permutation).

6. **Write the source, starting from the draft.**
   - **Draft first**: `python Script/AssetPorting/material/mgx.py emit <export dir> --install`. Copy `emitted/Material.slang` to `<RootName>.slang` and edit that (never edit inside `emitted/`).
   - **Make it readable**: replace node-id locals (`Multiply_3`, `TextureSample_1`) with meaningful names, group related stages, remove dead or redundant math (`cos`/`sin`, repeated `transpose`), and resolve every `TODO(mgx)`.
   - **Custom output nodes**: inspect every `*CustomOutput` node even if absent from `mgx lower`. For Clear Coat, UE `Normal` maps to `mo.clearCoatNormal` and `ClearCoatNormalCustomOutput` maps to `mo.normal`.
   - **Function library** (`python Script/AssetPorting/material/mgx.py functions <export dir>`): `mgx` automatically walks up to `HyperEngineExports/FunctionLibrary/`.
     - `reuse`: use as-is.
     - `missing` / `stale`: derive and start with the three header lines (`// ue-function: ...`, `// hash: ...`, `// name: ...`).
     - `draft`: finish `TODO(mgx)` markers.
     - `conflict`: stop and tell the user.
     - One UE function -> one Slang function named by its header `name` (multi-output functions return a struct; pass-throughs are comment-only and inlined).
   - **Read only `MaterialInput`** (`mi`), never `uViewData` / `uFrameData`.
   - **Library functions never take `MaterialInput` or `MaterialOutput`**: pass only the exact fields they read in the order `emit` uses (`normalWS`, `tangentWS`, `color`, `viewDirWS`, `time`, `frameIndex`, `positionRWS`, `pixelPosition`, `viewportSize`, `relativeWorldToObject`, `twoSidedSign`, `instanceIndex`, `subInstanceIndex`, `texCoord0`..`texCoord3`).
   - **Never declare `Texture2D` / `SamplerState`**: sample with `<Name>Texture.Sample(<Name>Sampler, uv)`.
   - **lowerCamelCase** for all declared identifiers (locals, params, struct fields, helpers); UpperCamelCase is reserved for `#define` material parameter macros.

7. **Cross-check against `pixel.hlsl`** (mandatory when present).
   Verify the compiled chain matches your translation for the default permutation. Note clearly if `pixel.hlsl` is missing, stale, or if non-default switch branches have no compiled reference.

8. **Scaffold the spec.**
   ```text
   python Script/AssetPorting/material/mgx.py scaffold <export dir> \
       --source <export dir>/<RootName>.slang \
       --out <export dir>/spec.json \
       [--asset Project/...] [--texture-dir Project/...] [--instance-dir Project/...] \
       [--blend opaque] [--private-name <TextureAsset>=<ShaderName>] [--on-exists skip|replace]
   ```
   Defaults for `--asset` and `--texture-dir` mirror the UE path under `Project/` (replacing `/Game/` or `/Engine/`).
   - Unreferenced parameters are dropped; unreferenced private textures are reported.
   - `grayscale` is used only when the material reads nothing but `.r`; never take `.g` or `.b` of a texture reported as `reads R`.

9. **Create the assets.**
   From `Build/Source/Tool/AssetCreator/Release/`:
   ```text
   AssetCreator.exe <export dir>/spec.json --validate
   AssetCreator.exe <export dir>/spec.json
   ```
   `AssetCreator.exe` does not compile the shader — ask the user to open the template in the Material Template Editor to verify shader compilation.

## Parameters & Static Switches

- `StaticSwitchParameter` / `StaticBoolParameter` is a runtime `bool` uniform, never `float` or `lerp`.
- Use real `if (UseX) { ... } else { ... }` whenever either side samples textures, calls functions, or does real work, keeping all branch-exclusive work inside the branch. Use `?:` / `lerp` only for trivial value selection.

## Unit Conversion, Handedness, Axes, Matrices

- **Units**: UE is centimeters, HyperEngine is meters. Convert every distance-calibrated literal against `mi.positionRWS` or world-space values by `0.01` (`/ 100`).
- **Curve Atlas rows**: expose `ParameterName` as a `float` parameter defaulting to `AtlasCurveIndex` (never bake it), keep the Atlas texture private (linear-color, clamp, no mips), and sample with:
  ```text
  u = (t * (AtlasWidth - 1) + 0.5) / AtlasWidth
  v = (RowParameter + 0.5) / AtlasHeight
  color = AtlasTexture.Sample(AtlasSampler, float2(u, v))
  ```
- **Handedness**: UE is left-handed, HyperEngine is right-handed (both Z-up). Negate rotation angles in `Custom` nodes / UV rotators (`radians(-rotDeg)`).
- **Axes**: UE is X-forward/Y-right/Z-up; HyperEngine is Y-forward/X-right/Z-up (only matters for world-axis assumptions, not object-local math).
- **Matrices**: row-vector `mul(vector, matrix)`. Reverse of `w2oLinear` is `mul(dirOS, transpose(w2oLinear))`. Per-axis scale uses columns (`transpose()`), not rows. Axis remaps on affine transforms apply to the whole `mul(pos, linear) + translation` result.

## Mandatory Self-Audit (separate final pass)

1. Every `mul(` has the vector first and matrix second.
2. Every rotation from an angle input negates the angle.
3. Every literal near world-space values is dimensionless or converted from cm to m.
4. Every per-axis scale from a matrix uses columns.
5. Every remap on an affine result is applied to the whole result.
6. Every declared identifier is `lowerCamelCase` and does not collide with any parameter or `<Name>Texture` / `<Name>Sampler`.
7. No library function takes `MaterialInput` or `MaterialOutput`.

## Reporting

Report: created assets and `AssetCreator` output; dropped parameters and manual `scaffold` overrides; channels read per texture; and what remains unverified (non-default switch branches, Editor shader compile, non-zero angle handedness, visual result).
