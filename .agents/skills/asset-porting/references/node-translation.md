# UE material node → slang translation

Node types are the `class` of a raw node (UE's `MaterialExpression` prefix already stripped; see `raw-format.md`). Two kinds matter: **property-free** nodes, fully described by their type and connections, and **property-carrying** nodes, where `props` (non-default values) plus `classes[<class>]` (defaults) and the pins' `default` values decide the result. A property-free node's behaviour never varies, so don't hunt for settings that don't exist; a property-carrying node is determined by its properties, so read them instead of guessing defaults from memory.

Anything `mgx audit` reports as an unknown node type, or that is listed under "no equivalent" below, is a question for the user, not something to improvise.

## Property-free nodes: direct mapping

**Arithmetic** — `Add`→`A + B`, `Subtract`→`A - B`, `Multiply`→`A * B`, `Divide`→`A / B`, `Fmod`→`fmod(A, B)`, `Modulo`→`A % B` (integer), `Power`→`pow(Base, Exponent)`, `OneMinus`→`1 - x`, `Abs`→`abs(x)`, `Sign`→`sign(x)`, `SquareRoot`→`sqrt(x)`, `Min`→`min(A, B)`, `Max`→`max(A, B)`, `Saturate`→`saturate(x)`, `Ceil`, `Floor`, `Round`, `Truncate`→`trunc`, `Frac`→`frac`, `Exponential`→`exp`, `Exponential2`→`exp2`, `Logarithm`→`log`, `Logarithm10`→`log10`, `Logarithm2`→`log2`.

**Trig** — `Sine`→`sin(x)` (UE's Sine node takes *turns*, not radians: `sin(x * 2 * PI)` unless the input is already pre-scaled; confirm against `pixel.hlsl`), `Arcsine`/`ArcsineFast`→`asin`, `Arccosine`/`ArccosineFast`→`acos`, `Arctangent`/`ArctangentFast`→`atan`, `Arctangent2`/`Arctangent2Fast`→`atan2(Y, X)`.

**Vector ops** — `DotProduct`→`dot(A, B)`, `CrossProduct`→`cross(A, B)`, `Normalize`→`normalize(x)`, `Distance`→`distance(A, B)`, `Length`→`length(x)`, `DeriveNormalZ`→`sqrt(saturate(1 - dot(xy, xy)))`, `AppendVector`→`float3(A, B.x)` / `float4(A, B)` by the widths of its inputs (use `vt` when present, otherwise infer from what is connected), `ComponentMask`→a swizzle built from its `R`/`G`/`B`/`A` booleans.

**Color** — `HsvToRgb` / `RgbToHsv`: standard conversion, written inline (no intrinsic). `SRGBColorToWorkingColorSpace`: pass through; HyperEngine textures declare their colour space at import, so do not add a manual gamma conversion.

**Derivatives** — `DDX`→`ddx(uv)`, `DDY`→`ddy(uv)` for UV-derived `float2` arguments only; derivatives of anything else have no portable equivalent, flag them. `TwoSidedSign`→`mi.twoSidedSign`.

**Builtins from `MaterialInput`** — `VertexNormalWS`→`mi.normalWS`, `VertexTangentWS`→`mi.tangentWS.xyz`, `VertexColor`→`mi.color`, `CameraVectorWS`→`mi.viewDirWS`, `PixelNormalWS`→`mo.normal` transformed to world space if available after the normal map, otherwise `mi.normalWS`, `TextureCoordinate`→`mi.texCoords[i]`, `PixelDepth`→`mi.positionRWS.w` (view depth in meters, `-positionVS.z`, set in `Shader/Material/Opaque.slang`), `WorldPosition` with `WPT_CameraRelative`→`mi.positionRWS.xyz` (meters, camera relative; an absolute world position needs `mi.positionWS`, see `Shader/Common/WorldCoordinate.slang`). `SceneTexelSize` / `ScreenPosition` have no equivalent yet; flag them. `CameraPositionWS` and `ObjectPositionWS` have no direct field in `MaterialInput`; flag them.

**Switches with no equivalent** — `QualitySwitch`, `ShaderStageSwitch`, `ShadingPathSwitch`, `PathTracingQualitySwitch`, `PathTracingRayTypeSwitch`, `RayTracingQualitySwitch`, `PreviousFrameSwitch`, `ReflectionCapturePassSwitch`, `VirtualTextureFeatureSwitch`, `DistanceFieldsRenderingSwitch`: pick the single input that matches how HyperEngine renders (usually the default or highest-quality one) and tell the user which; do not reproduce runtime branching that does not exist here. A function's vertex-shader-only branch (such as `CameraDepthFade`'s) is dropped the same way.

**No equivalent** — anything starting with `Substrate`, `RuntimeVirtualTexture`, `VolumetricCloud`, `SkyAtmosphere`, `MeshPaintTexture`; also `VolumetricAdvancedMaterialInput`, `AbsorptionMediumMaterialOutput`, `SubsurfaceMediumMaterialOutput`, `LandscapeVisibilityMask`, `DecalColor`, `DecalDerivative`, `DecalLifetimeOpacity`, `SkyLightEnvMapSample`, `FontSignedDistance`, `NaniteReplace`, `GIReplace`, `LightmassReplace`, `MaterialProxyReplace`, `ShadowReplace`. Flag them; do not invent a fallback. These are `unsupported` in `rules/nodes.json`, so `mgx audit` already stops on them when they are live. `IsFirstPerson` is fixed to `false` and `FirstPersonOutput` is dropped by the project's decision.

**Housekeeping** — `Reroute`, `NamedRerouteDeclaration`, `NamedRerouteUsage`: transparent, follow the value through.

## Property-carrying nodes you will meet constantly

| Node | Properties that matter | slang |
|---|---|---|
| `ScalarParameter`, `VectorParameter`, `StaticBoolParameter` | `ParameterName`, `DefaultValue`, `Group`, `SortPriority` | a material parameter; use the shader name `mgx scaffold` lists |
| `Constant`, `Constant2Vector`, `Constant3Vector`, `Constant4Vector` | `R`, `R`+`G`, `Constant` | inline literal (`float3(1, 0.5, 0.25)`), not a parameter |
| `TextureSampleParameter2D` | `ParameterName`, `Texture`, `SamplerType`, `SamplerSource` | `<Name>Texture.Sample(<Name>Sampler, uv)`; never declare the texture yourself |
| `TextureSample` (plain) | `Texture`, `SamplerType`, `SamplerSource` | a private texture; `scaffold` names it after its asset unless `--private-name` renames it |
| `TextureCoordinate` | the coordinate index and tiling properties | `mi.texCoords[index] * float2(UTiling, VTiling)` (tiling defaults to 1) |
| `Lerp` (`LinearInterpolate`) | none beyond its pins | `lerp(A, B, Alpha)` |
| `Clamp` | `ClampMode`, `MinDefault`, `MaxDefault` (pin defaults) | `clamp(Input, Min, Max)`; `CMODE_Clamp` with 0 and 1 is `saturate` |
| `SphereMask` | `AttenuationRadius`, `HardnessPercent` (pin defaults) | see below |
| `Fresnel` | `Exponent`, `BaseReflectFraction` (pin defaults), `Normal` implicit = `PixelNormalWS` | `pow(1 - saturate(dot(N, V)), Exponent) * (1 - BaseReflectFraction) + BaseReflectFraction` |
| `Panner` | `Speed`, `Time` implicit = game time, `Coordinate` pin default = texcoord index | `uv + Speed * mi.time` |
| `Rotator` | centre and speed/angle | standard 2D rotation around the centre; mind the handedness section of SKILL.md |
| `BumpOffset` | `HeightRatio`, `ReferencePlane`, `Coordinate` | `Material::bumpOffset(uv, cameraVectorTS, height, heightRatio, referencePlane)` with the tangent-space view direction `float2(dot(mi.viewDirWS, tangentWS), dot(mi.viewDirWS, bitangentWS))` |
| `StaticSwitchParameter`, `StaticSwitch` | `DefaultValue`, `ParameterName` | a runtime `bool` parameter and an `if`; see SKILL.md |
| `MaterialFunctionCall` | `MaterialFunction` | a call to the function ported from that function's graph |
| `Custom` | `Code`, `Inputs`, `AdditionalOutputs`, `AdditionalDefines`, `IncludeFilePaths` | paste `Code` (it is HLSL); check UE-specific intrinsics |

**`SphereMask`** (UE source, `MaterialExpressions.cpp`): `distance = |A - B|` when both are scalars, otherwise `length(A - B)`; `invRadius = 1 / max(1e-5, Radius)`; with the `Hardness` pin connected `softness = 1 - Hardness`, otherwise `softness = 1 - HardnessPercent * 0.01`; `mask = saturate((1 - distance * invRadius) / max(softness, 1e-5))`. A hardness of 100 percent therefore gives a near-binary mask.

## Texture parameters

A `TextureSampleParameter2D` named `NormalMap` becomes a `Texture_2D` parameter named `NormalMap`, and nothing else. **Do not write `Texture2D` / `SamplerState` declarations in the material source**: `MaterialShader::makeShaderSource` (`Source/Runtime/RenderBase/Shader.cpp`) generates the bindings from the parameter list. Sample with `<Name>Texture.Sample(<Name>Sampler, uv)`, **not** the bare parameter name: the bare name is only defined on non-bindless devices (`makeParameterDefines`), so it compiles on one machine and fails on another.

`SamplerType` is the node's own setting and is a strong hint for the colour space, but the asset's `srgb` (in the manifest) is what the texture is really imported with; they can disagree.

## Normal maps are always unpacked

A texture node with `SamplerType` `SAMPLERTYPE_Normal` is a normal map and UE **always unpacks it before the value reaches the graph**, even though no unpack node exists; it is hidden inside the sampler type, and visible only in `pixel.hlsl` as `UnpackNormalMap(Texture2DSample...)`. Whenever such a node feeds anything, unpack it: `Material::unpackNormal(sample.xy)` (`Shader/Common/MaterialBuiltinsCommon.slang`) takes the two channels and rebuilds Z, which is right whether or not the source stores a meaningful blue channel. Do not write your own copy.

Check the *sampling* node's own `SamplerType`, not the parameter's: a `TextureObjectParameter` can say `Normal` while the `TextureSample` that reads it says `Color`, and UE has been seen to disagree with itself. The unpack rule keys off the sampling node. If `pixel.hlsl` does not cover that branch, say so rather than choosing silently.

The green channel convention follows UE: the exporter records `flipGreen` per texture and `AssetCreator` sets the same flag on import, so do not flip anything in the shader.

## `vt` on a connection

`vt` (`Float1`...`Float4`) is UE's resolved type for that connection; when present, trust it over propagating widths by hand. It exists only for materials compiled with the New HLSL generator; a Legacy-translator material (check `manifest.json`, `valueTypes.available`) has none, and widths must be inferred from the nodes. Root outputs never carry `vt`.

## `outputs` → `MaterialOutput`

Each connected entry of `outputs` becomes one assignment at the end of `evaluateMaterial()`, using the field names currently in `Shader/Common/MaterialIO.slang` (read it fresh). Apply the entry's `swizzle` at that final assignment, not earlier.

## Material Attributes

When `materialProps.bUseMaterialAttributes` is true the only real output is `MaterialAttributes`; any other entry of `outputs` is a leftover connection UE ignores (`trace` and `audit` already skip it). The engine has no attributes struct: a bundle is `MaterialOutput` itself.

- `MakeMaterialAttributes` builds a `MaterialOutput`: assign **every** field from its pin. Do not rely on the struct's initial values, they differ from UE's attribute defaults (`baseColor` starts at 1, UE's BaseColor default is black). For an unconnected pin use UE's default: BaseColor 0, Metallic 0, Specular 0.5, Roughness 0.5, Emissive 0, Opacity 1, Normal (0,0,1), AmbientOcclusion 1.
- `BreakMaterialAttributes` reads fields of a `MaterialOutput`.
- A function input or output of type `MaterialAttributes` (call pins ending in `(MA)`) is a `MaterialOutput` parameter or return value.
- Pin to field: BaseColor `baseColor`, Metallic `metallic`, Specular `specular`, Roughness `roughness`, EmissiveColor `emissive`, Opacity and OpacityMask `opacity`, Normal `normal`, AmbientOcclusion `occlusion`; Anisotropy `anisotropy`, Tangent `anisotropyTangent`, ClearCoat `clearCoat`, ClearCoatRoughness `clearCoatRoughness` and ShadingModel `shadingModel` exist only when the template's settings have them. WorldPositionOffset, SubsurfaceColor, Refraction, CustomizedUVs, PixelDepthOffset and Displacement have no field; `audit` reports a live node that uses one.
- The `ShadingModel` expression node yields a shading model value and only matters for `From_Material`; otherwise the shading model is the template's.

## Constant switches

`QualitySwitch`, `FeatureLevelSwitch` and `RayTracingQualitySwitch` are resolved at compile time in UE. The rules take what `pixel.hlsl` was compiled with: `High` (else `Default`), `SM6` (else `SM5`, else `Default`), `Normal`. `trace` shows only that input and `audit` treats the others as dead; translate the chosen input as if the switch were not there. In the exported node the first array pin is named `Inputs` and carries the label `Low` (quality) or `ES2` (feature level); it is not used by these rules.

## Screen position

`ScreenPosition` has two outputs. `PixelPosition` is `mi.pixelPosition.xy` (UE: `SvPosition.xy - ViewRectMin`, and a view starts at 0 here). `ViewportUV` is `mi.pixelPosition.xy / mi.viewportSize`. `mi.pixelPosition.z` is the device depth, the value `SV_Position.z` holds; UE's node has no output for it.

A material may read nothing but `MaterialInput`: never `uViewData`, `uFrameData` or any other global. `pixelPosition` and `viewportSize` both describe the render target of the pass that evaluates the material, which is why they travel together.

## Local position and view properties

- `LocalPosition` is the pixel position in the object space of the instance: `mul(mi.positionRWS.xyz, (float3x3)mi.relativeWorldToObject) + float3(mi.relativeWorldToObject[0].w, mi.relativeWorldToObject[1].w, mi.relativeWorldToObject[2].w)` (the same computation as `Shader/Material/Decal.slang`). `LocalOrigin` `Instance` and `Primitive` are treated as the same origin. `IncludedOffsets` `ExcludeOffsets` equals `IncludeOffsets` here, because a vertex offset cannot be ported (WorldPositionOffset is unsupported), so there is never an offset to exclude. `InstancePreSkinning` is vertex-shader only and `audit` rejects it. The result is in meters like `positionRWS`, UE's in centimeters.
- `ViewProperty` accepts only `MEVP_TemporalSampleIndex` (UE: `View.TemporalAAParams.x`, the index in the TAA jitter sequence). It is `float(mi.frameIndex % 8u)`, which is exactly the engine's jitter index: `CameraProxy.cpp` uses `frameIndex % kJitterSampleCount` with `kJitterSampleCount = 8` and `FrameContext.cpp` fills `uFrameData.frameIndex`, which every template copies into `mi.frameIndex`, from the same counter. If that constant changes, change the 8 here. Any other `Property` is rejected by `audit`.

## Interpolators and texture objects

- `VertexInterpolator` is a pass-through: evaluate its input where its output is used. There are no custom interpolators on the engine side.
- `TextureObjectParameter` and `TextureObject` output the texture, not a sample. Pass it to the function input or `Custom` node it feeds as a `Texture2D` plus its `SamplerState`; a `Custom` node that calls `Tex.SampleGrad(TexSampler, ...)` refers to the sampler UE derives from the node's `SamplerSource`.
