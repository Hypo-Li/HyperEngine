# MaterialGraphExporter

UE 5.7 Editor plugin that exposes lossless material-graph semantics and material-specific generated HLSL to Unreal Python. It is intended as the native bridge for an AI material conversion pipeline.

The plugin does not modify Unreal Engine source and does not require compiling the engine. A normal C++ plugin build against an installed UE 5.7 is sufficient.

## Python API

```python
bridge_version = unreal.MaterialGraphExporter.get_bridge_version()
graph_result = unreal.MaterialGraphExporter.get_graph_semantics_json(material_or_function)
hlsl_result = unreal.MaterialGraphExporter.get_material_hlsl_sections(material)
connection_types_result = unreal.MaterialGraphExporter.get_material_connection_types_json(material)
```

`graph_result` exposes `success`, `json`, and `error`. On success, `json` contains:

- expressions keyed by full UObject path;
- ordered inputs with exact source expression, output index/name, and channel swizzle;
- reflected `OverridingInputProperty` fallback values for unconnected pins;
- candidate shader properties, with enum values stored by name and assets stored by path;
- connected material root outputs;
- native comment rectangle/text plus grouped expression paths;
- per-expression `name` (UObject short name) and `comment` (the node's `Desc`, omitted when empty);
- `classDefaults`: per expression class, the default value of every exportable property. A node's `properties` holds only values that differ from its class default, so an absent property means "the `classDefaults` value";
- per-expression `unserialized`: `[{property, reason}]` for properties that differ from the default but could not be serialized. Nothing is dropped silently;
- `materialProps`/`materialUnserialized` (root materials only): non-default editable `UMaterial` properties, same rules as expression properties;
- `materialDefaults` (root materials only): the default value of every exportable `UMaterial` property, for reading the properties omitted from `materialProps`.

`version` stays `1` and `GetBridgeVersion()` returns `1.x`, so existing consumers keep working; the added fields are identified by `revision` (currently `2`).

Exported properties are every non-transient, non-deprecated property declared by an expression subclass (including non-editable ones such as `NamedRerouteUsage.Declaration`), plus editable properties declared on `UMaterialExpression` itself. Struct values are serialized recursively as objects; `FExpressionInput`-shaped members and `FGuid` are skipped, and objects or arrays that end up empty are omitted.

Most fallback pins have one reflected property and are emitted as `default: { property, value }`. Composite fallbacks such as Panner `Speed` use `default: { properties: ["SpeedX", "SpeedY"], value: [x, y] }`. Optional inputs with no reflected literal fallback are marked `requiresBuiltinDefault: true`; the converter must resolve those through an explicit node-semantics table and must not silently substitute zero.

Comment membership first uses UE's `NodesUnderComment` cache when an editor graph has populated it. In headless operation it falls back to testing expression anchors against the native `SizeX`/`SizeY` rectangle. The result records `membershipSource` so the caller knows which mode was used.

`hlsl_result` exposes `success`, `error`, `translator`, `platform`, `quality`, `pixel`, `vertex`, and `uniforms`. It invokes the same public material translation/`FMaterialInsights` path used by UE 5.7's Material Stats HLSL panel, then returns only shader-string parameter sections rather than the full material template.

`connection_types_result` exposes `success`, `json`, and `error` (same shape as `graph_result`). On success, `json` contains a `connections` array, one entry per graph edge: `outputExpression`/`outputIndex` identify the source pin (matching the node paths and output indices already used in `graph_result`), `inputExpression`/`inputIndex` identify the consuming pin, and `valueType` is the resolved value type actually flowing through that edge (`Float1`, `Float2`, `Float3`, `Float4`, ...) as UE's compiler determined it -- not a declared/static type, since most material-expression pins (`Add`, `Multiply`, `AppendVector`, ...) don't have one. This is sourced from `FMaterialInsights::ConnectionInsights`, which only the New HLSL Generator populates; if the material still uses the Legacy translator, `success` is `false` and `error` says so explicitly rather than returning a silently-empty `connections` array.

## Build

Required Windows components:

- UE 5.7 installed engine;
- Visual Studio C++ toolchain supported by UE 5.7;
- Windows SDK;
- .NET Framework SDK 4.6 or newer (4.8 SDK recommended). This is the classic .NET Framework SDK component containing `NETFXSDK/include/um` and `NETFXSDK/lib/um`, not the modern .NET 8 SDK bundled with UE.

Run:

```powershell
cd C:\Code\MaterialGraphExporter
.\BuildPlugin.ps1
```

To install without packaging, copy or junction this directory to `<YourProject>/Plugins/MaterialGraphExporter`, regenerate project files, build the Editor target, then enable **Material Graph Exporter** and **Python Editor Script Plugin**.

## Inspect and test

After enabling the plugin, run from UE's Python console:

```python
import sys
sys.path.append(r"C:\Code\MaterialGraphExporter\Scripts")
import InspectMaterialGraphBridge as bridge_test
document = bridge_test.inspect("/Game/StarterContent/Materials/M_Tech_Hex_Tile")
```

The stricter contract test is in `Tests/test_bridge_contract.py`. Its `TEST_ASSET` must exist in the open project.

## Integration policy

- Graph semantics failure is fatal for export; it means shader behavior may be missing.
- HLSL failure is non-fatal because HLSL is supporting evidence rather than the graph source of truth.
- Consumers should prefer this bridge over Python reflection/T3D fallbacks whenever it is installed.
- Built-in defaults without an `OverridingInputProperty` remain the responsibility of the converter's explicit node-semantics table. The bridge never invents a numeric zero for an unknown built-in semantic.
