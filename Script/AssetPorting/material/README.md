# Material Graph Export V2

Two stages. Inside Unreal only the lossless collection runs; everything else is plain Python that
works on the saved files, so rules can be iterated without re-exporting.

Requires the `MaterialGraphExporter` bridge with graph revision 2 or newer (`Script/MaterialGraphExporter`).

## 1. Collect (Unreal Python)

```python
import sys, importlib
sys.path.append(r"<repo>/Script/MaterialGraphExportV2")
import ExportMaterialGraphV2 as v2
importlib.reload(v2)                         # needed when the module was imported earlier in this session

v2.export_material("/Game/Materials/M_X")    # or select one Material and call with no argument
v2.export_material("/Game/Materials/M_X", instances=["/Game/MI/MI_A", "/Game/MI/MI_B"])
v2.export_material_instances(["/Game/MI/MI_A", "/Game/MI/MI_B"])   # finds the root Material itself
v2.export_materials(["/Game/Materials/M_X", "/Game/Materials/M_Y"])
v2.export_selected()                         # Materials and/or Material Instances selected in the Content Browser
```

`export_selected()` and the list functions group by root Material: each root is exported once with the selected instances of it, an instance pulls in its root, and a selected Material alone is exported without instances. When several roots are exported, one that fails does not stop the others; a summary error lists the failures at the end. `output_directory` is only accepted when everything shares one root.

Writes `<Saved>/MaterialGraphExportsV2/<RootName>/`. A re-export replaces only the files listed here; anything else in the directory (`<RootName>.slang`, `spec.json`, `audit.json`) is kept. Exports made before the `raw/` subdirectory was dropped still load: every command accepts the `<RootName>` directory or its `raw/` directory.

| File | Content |
|---|---|
| `Material.json`, `Functions/<Name>.json` | Raw graph IR (version 4): nodes keyed by stable ids such as `Multiply_12`, connections stored once on the consuming pin, unconnected-pin defaults, comment groups. `<Name>` is the asset name; when two functions of one closure share it, the later asset path (sorted) gets `_<6 hex of sha1(path)>` appended, and `manifest.json` maps every asset path to its file |
| `Textures/<Name>.png` or `.exr` | The source pixels of every referenced texture (not UE's compressed data); PNG for LDR sources, EXR for HDR ones |
| `Instances/<Name>.json` | One flattened Material Instance: only the parameters whose effective value differs from the root Material's default, plus the base property overrides |
| `manifest.json` | Function closure, texture table, bridge/UE versions, whether resolved connection types and HLSL were available |
| `pixel.hlsl`, `vertex.hlsl`, `uniforms.hlsl` | UE's compiled HLSL sections, when available |

A graph that cannot be represented, a function that cannot be loaded, or a texture whose source data cannot be exported fails the whole export.

**Textures.** Each texture table entry holds `file` plus the UE settings that matter for re-importing it: `srgb`, `compression`, `noAlpha` (Compress Without Alpha), `flipGreen`, `addressX`, `addressY`, `filter`. `textures.py` maps them to the fields of an `AssetCreator` texture spec (`Source/Tool/AssetCreator`) and raises on a UE setting it has no mapping for. One rule goes beyond the mapping, because the `grayscale` compression keeps a single channel and a texture sampled with it only has a value in R, while UE returns the gray value in RGB as well (`MaterialTexture.ush`, `ProcessMaterialGreyscaleTextureLookup`). `scaffold` knows which channels the material reads from every texture (the `reads ...` column), and `grayscale` is only used when that is R alone: a single-channel PNG source (read from the file's PNG header) then gets it whatever UE's setting was, while a texture UE compressed as grayscale gets `default` as soon as anything else is read, or the channels cannot be told (a texture passed into a function). A single-channel source that keeps a color compression is expanded to gray RGB by `AssetCreator` when it imports it. `scaffold` reports each texture whose compression it changed. EXR sources are not affected.

**Instances.** A root Material is exported once per call however many of its instances are passed, and `Instances/` is kept when the root is exported again, so instances can be added over several calls. An instance chain is flattened: the engine's instances can only have a template as parent. Of the base property overrides only `BlendMode`, `OpacityMaskClipValue` and `TwoSided` can be expressed on the engine side; any other enabled override is recorded as `unsupportedBaseProperties` and makes `scaffold` fail.

## 2. Analyse (plain Python)

```
python mgx.py audit <export dir>          # writes <export dir>/audit.json, exit 1 on errors
python mgx.py lint-rules <export dir>...  # checks rules/nodes.json against saved exports
python mgx.py functions <export dir>      # state of each live function's translation in the library, see below
python mgx.py trace <export dir> ...      # readable dependency tree of an output, see below
python mgx.py lower <export dir> ...      # flat, ordered text of every graph, one line per node, see below
python mgx.py plan <export dir>           # one-screen work order, see below
python mgx.py emit <export dir> ...       # mechanical slang drafts, see below
python mgx.py scaffold <export dir> ...   # parameter list and AssetCreator spec, see below
python -m unittest discover -s tests
```

`audit` covers the whole function closure in one run: structural validity, node types without a
rule, unsupported nodes, properties the bridge could not serialize, unconnected pins without a
known implicit default, and properties a rule does not account for. Only nodes reachable from an
output are errors; unreachable ones are warnings.

### Function library

Material functions are translated once and shared. The library is `<export root>/FunctionLibrary/` (the directory that holds the material export directories; `--functions <dir>` overrides it), and a function's file mirrors its UE asset path without the project level: `/Engine/Functions/A/MF_X.MF_X` is `Engine/Functions/A/MF_X.slang`, `/Game/F/MF_Y.MF_Y` is `Game/F/MF_Y.slang`. Every file starts with

```
// ue-function: /Engine/Functions/A/MF_X.MF_X
// hash: 0123456789ab
// name: MF_X
```

`hash` is the first 12 hex digits of a SHA-1 over what the function computes (node classes, properties, pins, outputs; not position, comments, comment boxes or value types), `name` is the shader function name call sites use.

```
python mgx.py functions <export dir> [--functions <library dir>]
```

lists the functions called from live nodes, callee first, each with its asset path, library file, shader name and a status: `reuse` (header matches the graph), `stale` (the graph changed since the file was written), `missing`, or `conflict` (the file has no header, or names another function). For anything but `reuse` it prints the header to write. A shader name shared by two functions is an error; a suggested name that is already taken gets `_<6 hex>` appended. Exit code 1 on a conflict or a name clash, 0 otherwise.

### Trace

```
python mgx.py trace <export dir> [--graph Material|<FunctionName>|<function asset path>] [--target <output|function output|node id>]...     [--set "<ParameterName>=true|false"]... [--defaults]
```

A function is shown by its asset name; when two functions of the export share it, call lines and headers show the full asset path instead, and `--graph` with the bare name lists the candidates.

Prints, per target, the tree of everything the output depends on. Each line is `pin <- source.outpin .swizzle [vt] : node` with the node's non-default properties, the artist's comment and the comment box it sits in (shown where the box changes). It resolves the parts that are easy to misread: unconnected pins (`Coordinates = TextureCoordinate[0]`, `Time = builtin GameTime`, a property's value), the callee's default for a function input that was left unconnected, and the name behind a named reroute. A node already expanded in the same tree is marked `(above)`.

A static switch shows both branches under a `select:` line. `--set` folds the switches driven by that parameter (UE name or shader name; inside a function, by function input name); `--defaults` folds every switch to its default, which is the permutation in `pixel.hlsl`.

### Lower

```
python mgx.py lower <export dir> [--out <dir>] [--set "<ParameterName>=true|false"]... [--defaults]
python mgx.py lower <export dir> --graph Material|<FunctionName> [--target <output|function output|node id>]...
```

Where `trace` prints a tree, `lower` writes the same resolved information as a flat list that is easy to read top to bottom and to translate: `<export dir>/lowered/Material.txt` and `lowered/Functions/<name>.txt` for every function the material really calls (`--out` picks another directory; the files of an earlier run are replaced, anything else is left alone). With `--graph` it prints one graph instead of writing files.

```
# MaterialAttributes
ScalarParameter_9 = ScalarParameter "Height Intensity" default=0.25 group="Height" {"SliderMax":1}
Multiply_2 = Multiply(A=Constant_3, B=ScalarParameter_9)
LinearInterpolate_3 = LinearInterpolate(A=0  (property ConstA), B=Constant_15, Alpha=MaterialFunctionCall_4)
TextureSampleParameter2D_15 = TextureSampleParameter2D "Color Map" texture=T_White_Color(Coordinates=StaticSwitchParameter_23, ...)
Multiply_27 = Multiply(A=TextureSampleParameter2D_15.RGB .rgb, B=VectorParameter_4.RGB .rgb)
[MaterialAttributes] = MaterialFunctionCall_8
```

- One line per node, named by its id in the JSON, in dependency order: a line only reads lines above it, and a node needed by several outputs is defined once, under the first output that needs it (there is no `(above)`).
- References are `<id>[.output] [.swizzle] [value type]`. A pin that is unconnected shows the value the engine will use (`TextureCoordinate[0]`, `builtin GameTime`, a property's value, the callee's default for a function input), and an unconnected pin that means nothing is left out.
- A literal or built-in shows its effective values, not only the ones that differ from the default (`Constant {"R":0}`, a `ComponentMask` with all four channels), as does every property the rule says the node's meaning depends on. A `Custom` node is followed by its code, each line prefixed with `|`.
- A constant switch (`QualitySwitch`, ...) shows only the chosen input and the nodes behind the others are not listed; a static switch keeps both branches, or is folded with `--set` / `--defaults` exactly as in `trace`, in which case only the chosen branch is listed and the header says what was folded.
- The artist's comment and the comment box a node sits in are kept.

### Plan

`python mgx.py plan <export dir> [--functions <library dir>]` prints one screen: the audit result (errors listed, scaffold refuses while there are any), the material settings `scaffold` would derive (or why it cannot), parameter, texture and instance counts, the state of every live function in the library, which function drafts have no open point and which have how many and why, and the next steps. It runs `audit`, `scaffold`'s analysis and `emit` in memory and writes nothing.

### Emit

`python mgx.py emit <export dir> [--install] [--all] [--out <dir>] [--functions <library dir>]` writes mechanical slang drafts into `<export dir>/emitted/`: `Material.slang` (the `evaluateMaterial()` body) and `Functions/<name>.slang` for every live function the library lacks (`--all` also drafts the ones it has). A function draft starts with its library header (`ue-function`, `hash`, `name`), so a draft with nothing left to decide is already a valid library file: `--install` writes every such draft into the library when it lacks the function or has it stale, and never over a `conflict` or a `draft`.

The generator is rule-driven: each node class has an `emit` entry in `rules/nodes.json` (`expr` is a template over the pin names, `width` how the result width follows, `handler` a code path for the ones that need it) or a handler in `emit.py`; the pin names come from real exports and the formulas from the UE source (`If`, `SphereMask`, `Sine` and `Cosine`, the attribute defaults).

- **One local per node** in dependency order, named by its JSON id, typed from the widths it can tell (`vt` when the export has it, the rules otherwise) and `let` when it cannot. Constants, parameters, aliases, constant switches and the built-ins (`TextureCoordinate`, `PixelDepth`, `ScreenPosition`, ...) are written inline instead.
- **Signatures** come from the function graph: `MaterialInput mi` first when the body or a callee reads it, one parameter per `FunctionInput` (a texture is the texture and its sampler), a struct `<Name>Result` when there are several outputs, whose fields are the output names. An unconnected input at a call site takes the callee's default.
- **A Material Attributes bundle** is a `MaterialOutput` with every basic field assigned (UE's defaults for the unconnected attributes).
- **`TODO(mgx)`** marks what a rule cannot decide: a node class with no `emit` rule, an unsupported property value, an unconnected input with no default, an unknown width, and every `Custom` node (its UE HLSL is pasted into a helper function to be adapted). A library file that still contains the marker has the status `draft` in `mgx functions` and blocks `scaffold`. `NOTE(mgx)` lines are information (static switches written as `?:`, meter-versus-centimeter built-ins) and block nothing.
- **Not decided by a draft:** the centimeter-to-meter conversion of literals, handedness, `if` instead of `?:`, simplification.

## 3. Scaffold an AssetCreator spec

Without `--source`, `scaffold` lists every parameter with the shader name it will get (spaces and other non-identifier characters removed, so `Logo?` becomes `Logo`), its type, group and the channels it is read through. Write the material source against those names (a texture parameter `Name` is sampled as `NameTexture` / `NameSampler`), then:

```
python mgx.py scaffold <export dir> --source M_X.slang --out spec.json \
    --asset Project/Materials/M_X --texture-dir Project/Textures/X \
    [--blend opaque] [--private-name T_Foo=FooMask] [--instance-dir Project/Materials/Instances]
```

- `--source` is the material's root file (`evaluateMaterial()` and helpers without a function of their own). The library files of the live functions are put in front of it, callee first, and everything is joined into `<out>.slang`, which is what the spec points at; a single source and no live function is referenced in place. `scaffold` stops with exit code 2 when a live function is not `reuse`, two share a shader name, or the source defines a library function again.
- Parameters the source does not reference are dropped and listed in the report; a private texture (a plain `TextureSample`) is named after its asset unless `--private-name` renames it, and is dropped the same way when unreferenced.
- A vector parameter becomes `float3` unless something reads its alpha. Groups are ordered by priority then name, parameters by group, sort priority, then name; ungrouped ones come last.
- Material settings come from the UE material. `--domain`, `--blend` and `--shading` override them (the report says so); a UE setting with no engine equivalent is an error until overridden.
- Every Material Instance in `Instances/` becomes an `instances` entry on the one generated template, never a second template.
- `AssetCreator <spec.json>` then writes the assets.

## Rules

`rules/nodes.json` is the only place that declares what a node type means. Each entry has a
`kind` (`expr`, `builtin`, `literal`, `param`, `texture`, `select`, `pick`, `choose`, `call`, `custom`,
`alias`, `io`, `output`, `unsupported`) and optionally:

- `prefer` (`choose`): the input pins of a compile-time constant switch in order of preference; the node resolves to the first one that is connected, else the last. `QualitySwitch` prefers `High`, then `Default`; `FeatureLevelSwitch` `SM6`, `SM5`, `Default`; `RayTracingQualitySwitch` `Normal`. These match the permutation UE compiled into `pixel.hlsl` (`High`, `PCD3D_SM6`). Only the chosen input is live, so the branches the engine never takes need no rules, and `trace` shows only that input.
- `attributes` (`MakeMaterialAttributes`, `BreakMaterialAttributes`): attribute pin to `MaterialOutput` field. An attribute not listed (`WorldPositionOffset`, `SubsurfaceColor`, `Refraction`, `CustomizedUVs`, `PixelDepthOffset`, `Displacement`) has no field, and a live node that feeds or reads one is `unsupported-attribute-live`.

- `pins`: how an unconnected pin behaves (`builtin`, `prop`, `pin`, `ignored`);
- `consumes` / `ignores`: node properties the rule accounts for, enabling the unconsumed-property check;
- `paramType` (`float`, `vector`, `bool`, `texture2d`): marks a parameter node for `scaffold`;
- `extends`: inherit another entry; a trailing `*` in a key matches a type prefix.

**Material Attributes.** When the material has Use Material Attributes, UE compiles only the `MaterialAttributes` pin; connections left on the other root pins are leftovers (`Material.cpp` `CompilePropertyEx`), so `audit`, `trace` and `scaffold` ignore them (the export still records them). There is no attributes struct on the engine side: a bundle maps to the fields of `MaterialOutput`. `scaffold` follows the bundle from the root through aliases, constant switches and function calls to the `MakeMaterialAttributes` node to learn which attributes are connected (for the shading model and anisotropy settings), and says which it found.

**Vertex interpolators** are `alias` rules: the engine has no custom interpolators, so the input is evaluated per pixel, which is also what UE does when a compiler bypasses interpolators. A `TextureObjectParameter` is a `texture2d` parameter whose value is the texture itself, passed to a function input or a `Custom` node rather than sampled at the node.

A node type without an entry is not automatically an error. If it is plain math by its name (not ending in `Parameter`, `Switch`, `Interpolator` or `MaterialAttributes`, not `ShadingModel`, no plugin namespace), `audit` treats it as a generic expression and reports it as `generic-node` info; it becomes an error as soon as the export shows something a name does not explain: a property that differs from its default (`unruled-prop`), an unconnected pin with an implicit default (`unresolved-implicit-default`), or an unserialized property. Anything else without an entry is `unknown-node-live`. Built-ins the engine has no input for need an explicit entry, since a generic expression would pass them silently. `supportedValues` on a rule whitelists the values of a property (`LocalPosition` accepts the `Instance` and `Primitive` origins, `ViewProperty` only `MEVP_TemporalSampleIndex`); any other value is `unsupported-value-live`. `scaffold` runs the audit first and stops with exit code 2 on any error, so a parameter node that is not understood cannot silently drop out of the parameter list.

Add support by adding entries and re-running `audit` on saved exports.
