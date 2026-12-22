# Reading a raw export

`<Saved>/MaterialGraphExportsV2/<RootName>/` is written by `Script/MaterialGraphExportV2/ExportMaterialGraphV2.py`. A re-export replaces only the files in the table below; files you put next to them (`<RootName>.slang`, `spec.json`, `audit.json`) are kept. Exports from an earlier version have the same files in `<RootName>/raw/`.

| File | What it is |
|---|---|
| `Material.json` | The root material graph |
| `Functions/<Name>.json` | One file per material function in the call closure; `<Name>` is the asset name, with `_<6 hex>` appended when two functions of the closure share it (`manifest.json` maps each asset path to its file) |
| `Instances/<Name>.json` | One flattened Material Instance (see the instances section of SKILL.md) |
| `Textures/<Name>.png` / `.exr` | Source pixels of every referenced texture |
| `manifest.json` | `owner`, texture table (`file` plus `srgb`, `compression`, `noAlpha`, `flipGreen`, `addressX/Y`, `filter`), function map, `valueTypes.available`, `hlsl` meta |
| `pixel.hlsl`, `vertex.hlsl`, `uniforms.hlsl` | UE's compiled HLSL for the one permutation UE compiled |

## A graph file

```json
{
  "kind": "material|function", "owner": "/Game/...",
  "classes": { "Multiply": { "ConstA": 0.0, "ConstB": 1.0 } },
  "nodes": { "Multiply_12": { "class": "Multiply", "comment": "...", "props": {...},
             "in":  [ { "pin": "A", "label": "A", "from": ["Constant_3", 0], "swizzle": "rgb", "vt": "Float3" },
                      { "pin": "B", "default": { "property": "ConstB", "value": 0.5 } },
                      { "pin": "C", "implicit": true, "optional": true } ],
             "out": ["", "R"], "unserialized": [...] } },
  "outputs": { "BaseColor": { "from": ["Multiply_12", 0], "swizzle": "rgb" } },
  "groups": [ { "comment": "...", "nodes": [...], "source": "anchorContainment" } ],
  "parameterGroups": [ { "name": "...", "sortPriority": 0 } ],
  "materialProps": {...}, "materialDefaults": {...}
}
```

- **Ids** are UE object names without the `MaterialExpression` prefix and stay stable across exports. `class` is the node type; a class from another module is written `Module.Name`.
- **`props` holds only values that differ from the class default; `classes[<class>]` has the defaults.** A property that is absent from `props` has the `classes` value. `materialProps` / `materialDefaults` work the same way for the root material.
- **Connections are stored once, on the consuming pin** (`in[].from`). There is no `links` array; build the consumer map yourself when you need it. `ref` values (`{"ref": "<id>"}`) in `props` are object references to another node of the same graph.
- `outputs` are the connected root outputs. A function graph has no `outputs`; its results are its `FunctionOutput` nodes (named by `OutputName`, default `Result`).
- `comment` is the artist's note on the node and `groups` are comment boxes. Both are the best hints about intent. A group with `source: anchorContainment` was assigned by node anchor only, so its membership is approximate.

## Pins

- **Pin identity is the reflected property name** (`pin`); `label` is the editor's display name when it differs (`StaticSwitch`'s `A`/`B` are labelled `True`/`False`; `TextureSample`'s `AutomaticViewMipBiasValue` is labelled `Apply View MipBias`).
- **`from: [id, pin]`**: `pin` is the source output's name when that name is unique and non-empty, otherwise its integer index. `out` lists the source's output names (`""` for an unnamed output).
- **A node id repeated across branches does not mean the same value.** A multi-output node (a function call, a `Custom` with additional outputs) is read through different pins at different places; always read the pin.
- **`swizzle` is the channel mask UE applies to the source output.** For nodes whose outputs are channel presets (texture samples, vector parameters, `WorldPosition`) the output name is only a label and the swizzle says what is read: `TextureSampleParameter2D_1.AO` with swizzle `b` is `.b`. For nodes whose outputs are genuinely different results (function calls) the pin selects the result.
- **Unconnected pins:**
  - `default`: the reflected fallback value, `{property, value}`, or `{properties, value}` for composite fallbacks. For a coordinate pin (`Coordinates`, `Coordinate`) the value is a **texcoord index**, not a number to compute with.
  - `implicit: true`: UE supplies a built-in value that is not a property. `Script/MaterialGraphExportV2/rules/nodes.json` (`pins`) says which; `mgx audit` reports the ones it does not know.
  - Neither: a function call input; see below.
  - `optional: true` only says the pin may stay unconnected.
- `vt` is the compiler's resolved value type of the connection (`Float3`...). It exists only when the material uses the New HLSL generator; a Legacy-translator material has none, so infer widths from the nodes.
- `unserialized` lists properties the bridge could not serialize. `mgx audit` fails on those that matter.

## Things that need care

**Static switches.** `StaticSwitchParameter` picks `A` (True) or `B` (False) by its own `DefaultValue` (`props`, else `classes`). A bare `StaticSwitch` picks by its `Value` pin, or by its `DefaultValue` when `Value` is unconnected; `Value` is often a `FunctionInput`, so the choice is made per call site. Port a switch as a runtime branch unless it is constant; see SKILL.md.

**Function calls.** `props.MaterialFunction` is the function's asset path; the graph is `manifest.graphs.functions[<path>]`.
- A call input's `pin` / `label` is the function input's name plus a type suffix, `Fade Length (S)`. Strip the trailing ` (X)` to find the callee's `FunctionInput` with that `InputName`.
- An unconnected call input takes the callee `FunctionInput`'s default: when `bUsePreviewValueAsDefault` is true it is whatever feeds that node's `Preview` pin (it can be an expression such as a `TextureCoordinate`), otherwise its `PreviewValue`. If it is false the input is required and an unconnected one is an error.
- The call's `out` names are the callee's `FunctionOutput` `OutputName`s.

**Named reroutes and reroutes** are transparent. A `NamedRerouteUsage` reads its declaration through `props.Declaration`; the declaration's own input is the value.

**`Custom`.** `props.Code` is HLSL; input pins are named by `Inputs[].InputName` and are the variables the code uses; `AdditionalOutputs` and `AdditionalDefines` carry the extra outputs and `#define`s. UE-specific intrinsics in the code have to be checked against slang.

**Dead nodes.** Only nodes reachable from `outputs` (and from nodes without outputs, such as an ignored sink) matter. `mgx audit` reports live and dead nodes separately.

**Colour spaces and sampling.** A texture node's `SamplerType` (`SAMPLERTYPE_Normal`, `SAMPLERTYPE_LinearColor`...) is the node's own setting; the asset's `srgb` and `compression` are in the manifest. They are different things and can disagree.

## Compiled HLSL

`pixel.hlsl` is what UE's compiler produced for the permutation it compiled: the static switch defaults of the root material, with every default, built-in and switch already resolved. Branches of other permutations do not exist in it. It is the reference to check a translation against, but it is only as current as UE's last compile of the asset; if it contradicts the graph in a way you cannot explain, say so instead of choosing one.
