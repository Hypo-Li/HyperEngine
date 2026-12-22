# HyperEngine Python API

The editor provides `hyp` as the `HyperEngine` module. The Python execution context persists between runs until it is reset. Resetting the context does not undo scene changes or reset imported modules. Script changes currently have no undo; an exception can leave earlier changes in place. Objects can become invalid when a scene is replaced or an object is destroyed; check `is_valid` before reusing a stored object.

## Module

- `context.scene -> Scene | None`: the current scene supplied by the host, or `None` if unavailable. Read again after a scene change.
- `HString(value: str)`: construct an interned name. Reuse it where an API accepts `HString | str`. `str(value)` returns its text.

## Object

`guid`, `class_name` and `is_valid` are read-only properties. `is_a(type)` checks an engine class and `as_(type)` attempts a cast. Object references do not keep the underlying engine object alive; accessing a stale reference raises `StaleHandleError`.

## Scene

- `entities`: read-only list of entities.
- `create_entity(name: HString | str) -> Entity`.
- `find_entity(name: HString | str) -> Entity | None`; also accepts a `Guid`.
- `destroy_entity(entity: Entity, destroy_children: bool = False) -> bool`.

## Entity

`name`, `sibling_index`, `visible` and `mobility` are writable. `transform`, `scene`, `parent`, `children` and `components` are read-only. `set_parent(parent, mode=ReparentMode.Keep_World)`, `add_child(child, mode=ReparentMode.Keep_World)` and `remove_child(child, mode=ReparentMode.Keep_World)` manage hierarchy. `add_component(type)`, `get_component(type)`, `get_components(type)` and `remove_component(component)` manage components.

## Transform

`local_position`, `local_rotation`, `local_scale`, `world_position`, `world_rotation` and `world_scale` are writable. Local and world forward, right and up vectors are read-only. Position uses `double3`, scale uses `float3`, and rotation uses `Quaternion`.

## Component and assets

`Component.entity` is read-only. `Material` has no additional bound members. `Mesh` exposes read-only `lod_count`, `material_count`, and `bounds`, plus `get_material(index)` and `get_section_count(lod_level)`; invalid indices raise `IndexError`. `StaticMesh` derives from `Mesh`.

`StaticMesh.virtual_geometry` is a writable boolean. Setting it updates the mesh and notifies renderers. Asset changes are not marked dirty or saved automatically; call `asset.set_dirty(True)` and check the result of `asset.save()` to persist them.

`StaticMesh.set_material_slot(index, material)` replaces an existing material slot with a `Material` object; `None` is not accepted. An invalid index raises `IndexError`. The change notifies renderers but does not mark the asset dirty or save it automatically.

`Mesh.bounds` is a `BoxSphereBoundsf` copy in the mesh's local space; it does not include an entity transform or automatically include the entity origin. The underlying mesh caches its bounds; when the cache is dirty, access may update it using LOD data. Editing the extracted box does not change the mesh.

`MeshRenderer` derives from `Component`. Its `override_material_count` is read-only; `sort_order`, `cast_shadow` and `receive_decals` are writable. The methods `get_override_material(index)`, `set_override_material(index, material)` and `get_effective_material(index)` operate on material slots. `material` may be `None` when clearing an override. `sort_order` must fit in a signed 8-bit integer. `StaticMeshRenderer` derives from `MeshRenderer` and adds a writable `mesh` property.

`Light` derives from `Component` and has writable `intensity`, `color`, `use_temperature`, `temperature` and `cast_shadows` properties. `DirectionalLight` derives from `Light` and adds `affect_atmosphere`, `atmosphere_sun_light_index`, `transition_fraction`, `distance_fadeout_fraction` and `shadow_caster_min_screen_radius`.

`Collider` derives from `Component` and has writable `is_trigger`, `motion_type`, `mass`, `override_mass` and `center`. Mass must be positive; dynamic motion is rejected for colliders that do not support it. `MeshCollider` derives from `Collider` and adds `mesh` and `lod_level`.

## Assets

`Asset` represents a registered asset, not its loaded root object. Asset operations require an initialized engine and must run on its main thread. Virtual paths use `Engine` or `Project` roots, forward slashes, and no `.asset` extension.

- `hyp.assets.get(path: str | Guid) -> Asset | None`: look up an asset by virtual path or root object GUID. An invalid path raises `ValueError`; a valid but unregistered asset returns `None`.
- `hyp.assets.find(keyword: str = "", directory: str | None = None, recursive: bool = True, root_class: type | str | None = None, include_derived: bool = True) -> list[Asset]`: search registered assets. The keyword is a case-sensitive substring of the asset name. Results are ordered by virtual path; no asset contents are loaded. `root_class` may be a bound Python class or an engine class name. If a matching asset's root type cannot be resolved, type-filtered search raises `RuntimeError`.
- `hyp.assets.list_directory(path: str) -> dict`: return `{"directories": list[str], "assets": list[Asset]}` for direct children. Directory paths are virtual and sorted; the asset list is sorted by path. Physical directories, including empty ones, are listed, while asset entries come from the registered asset manager. Invalid paths raise `ValueError`; nonexistent directories raise `FileNotFoundError`.
- `hyp.assets.create_directory(path: str, exist_ok: bool = True) -> str`: create a virtual directory and any missing parents under `Engine` or `Project`, returning the normalized virtual path. An existing directory raises `FileExistsError` when `exist_ok` is false; a file at the target or an inaccessible path raises an error.

`Asset.guid` identifies the asset's root object, and `Asset.is_valid` checks whether the asset is still registered. `Asset.path`, `Asset.name`, `Asset.class_name`, and `Asset.is_loaded` are read-only and reflect the current asset record. `class_name` is the actual engine root type name, or `None` if unavailable. Moving or renaming an asset updates its path; after deletion, `guid` remains accessible but other asset operations raise `StaleHandleError`.

- `Asset.get_root_object() -> Object | None`: return the loaded root object without loading it, or `None` if not loaded.
- `Asset.get_or_load_root_object() -> Object`: load if needed and return the root object. An unresolved root type or load failure raises `RuntimeError`.

Search results describe registered assets, not every file on disk. Files added externally after the asset manager's initial scan may not be registered. Loaded root objects use the existing non-owning object reference behavior and can become invalid when unloaded or destroyed.

## Values and enumerations

`Guid` supports construction, comparison, `is_valid()`, `to_string()` and `Guid.new_guid()`. `Quaternion()` or `Quaternion(w, x, y, z)` has writable components. Vector types are `float2/3/4`, `double2/3/4`, `int2/3/4` and `uint2/3/4`; their components and basic arithmetic are exposed. Matrix types are `float3x3`, `float4x4`, `double3x3` and `double4x4`.

`Boxf` is an axis-aligned box with writable `min` and `max` `float3` values and read-only `center`, `extent`, and `size` properties. `extent` is half of `size`. Read or assign `min` and `max` as whole vectors; they are returned by value. An empty box has `min` greater than `max` on at least one axis; its `center`, `extent`, and `size` do not represent a valid spatial range.

`BoxSphereBoundsf` and `BoxSphereBoundsd` provide read-only `center`, `box_extent`, `sphere_radius`, `box`, and `sphere` properties. The box and sphere share `center` and independently bound the underlying geometry; the sphere need not contain the entire box. The `f` and `d` variants use float and double components respectively. A negative `sphere_radius` denotes empty bounds, while zero denotes a point. `box` returns a `Boxf` or `hyp.editor.Boxd`; `sphere` returns a `Spheref` or `Sphered`, whose `center` and `radius` properties are read-only.

`ReparentMode` has `Keep_World`, `Keep_Local`, `Reset_Local`; `Mobility` has `Static`, `Dynamic`; `MotionType` has `Static`, `Dynamic`, `Kinematic`.

## Example

```python
scene = hyp.context.scene
entity = scene.find_entity("Player")
if entity is not None:
    print(entity.name, entity.transform.world_position)
```

## Editor

Context properties are read-only and reflect the current state when accessed.

- `hyp.context.scene -> Scene | None`: the current scene, or `None` if no scene is available.
- `hyp.context.selected_entities -> list[Entity]`: a snapshot of the selected entities, in unspecified order. An empty selection returns an empty list.
- `hyp.context.last_selected_entity -> Entity | None`: the editor's last selected entity, or `None`. When that entity is deselected, the editor may choose another selected entity without preserving selection order.
- `hyp.context.play_state -> PlayState | None`: the current scene's state, or `None` when no scene is available. `PlayState` has `Stopped`, `Playing`, and `Paused` values. The editor Python window and MCP execution currently require a stopped scene.
- `hyp.editor.compute_entity_bounds(entity: Entity, include_children: bool = False) -> BoxSphereBoundsd`: compute world-space box and sphere bounds containing each included entity's world position and renderer bounds. With `include_children=True`, include all descendants. Focus separately aggregates renderer spheres for the entity and descendants, so its resulting sphere may differ. Collider bounds are not currently included. A stale entity reference raises `StaleHandleError`.
- `Boxd.min` and `Boxd.max` are writable `double3` values. `Boxd.center` and `Boxd.extent` are read-only; extent is half the box size.

Editor selection and bounding box operations require an editor host; accessing them without an editor provider raises `RuntimeError`. Entity references do not keep objects alive. Re-read context properties after changing scenes or selections, and check `is_valid` before reusing saved references.
# Material and asset creation

`hyp.assets.create(path, root_class, save=False)` creates an asset under `Engine/` or
`Project/`. `root_class` is a concrete reflected object class or its class name.
Existing paths are rejected. Create material templates and instances through
this entry point, then obtain their root objects from the returned asset.
`Asset.save()` creates parent directories and returns a
boolean; `Asset.is_dirty` and `Asset.set_dirty(bool)` expose the explicit dirty
flag. A failed `save=True` raises an exception after registration, so the asset
can still be found by path and saved again.

```python
asset = hyp.assets.create("Project/Materials/Example", hyp.MaterialTemplate)
material = asset.get_or_load_root_object()
material.blend_mode = hyp.BlendMode.Opaque
material.add_parameter("Tint", hyp.float4(1, 1, 1, 1), "Surface")
material.material_source = "..."
material.apply()
asset.save()
instance_asset = hyp.assets.create("Project/Materials/ExampleInstance", hyp.MaterialInstance)
instance = instance_asset.get_or_load_root_object()
instance.template = material
instance.set_parameter_overridden_value("Tint", hyp.float4(1, 0, 0, 1))
instance.set_parameter_override_enabled("Tint", True)
instance_asset.save()
```

`MaterialTemplate` exposes `material_domain`, `material_usage`, `blend_mode`,
`alpha_cutoff`, `dither_opacity_mask`, `shading_model`, `double_sided`,
`tangent_space_normal`, `anisotropic`, `decal_write_flags`, `derivative_mode`,
`material_source`, and `vertex_position_offset_source`. Read-only properties are
`is_time_dependent`, `requires_implicit_derivatives` (possibly `None`),
`has_vertex_position_offset`, `parameter_count`, `parameter_groups`,
`material_function_libraries`, and integer `dirty_flags`. `apply()` updates the
material; shader diagnostics are not returned by this API.

Parameter methods are `add_parameter(name, default_value, group='')`,
`remove_parameter(index_or_name)`, `get_parameter_name(index)`,
`get_parameter_index(name)` (returns `None` if absent),
`get_parameter_default_value(index_or_name)`,
`set_parameter_default_value(index_or_name, value)`, and
`swap_parameters(index_a, index_b)`. Values accept `bool`, `int`, `float`,
`float2`, `float3`, `float4`, typed texture references, or a `Font` reference.
For a texture with a sampler override pass `(texture, sample_state)`; texture
values are returned as `(texture, sample_state_or_None)`.

Group methods are `add_parameter_group(name)`, `remove_parameter_group(name)`,
`rename_parameter_group(old, new)`, `swap_parameter_groups(a, b)`, and
`set_parameter_group(parameter_name, group)`. Private texture methods are
`add_private_texture(name, texture, sample_state=None)`,
`set_private_texture_value(index_or_name, value)`,
`remove_private_texture(index_or_name)`, and `get_private_texture_index(name)`
(returns `None` if absent). Function libraries support
`add_material_function_library`, `remove_material_function_library`, and
`can_add_material_function_library`.

`MaterialInstance.template` accepts a `MaterialTemplate` or `None`.
`set_parameter_overridden_value(index_or_name, value)`,
`set_parameter_override_enabled(index_or_name, enabled)`,
`get_parameter_override(index_or_name)` and
`get_parameter_effective_value(index_or_name)` resolve names through the
template. The raw override is a dictionary with `name`, `enabled`, and `value`,
or `None` if the template's pending changes have not yet been applied.
The read-only `effective_blend_mode` comes from the template and defaults to
`BlendMode.Opaque` when no template is assigned. Optional properties `alpha_cutoff_override` and
`double_sided_override` accept `None`; the corresponding `effective_` properties
are read-only. Changes to an asset are not automatically marked dirty: call
`asset.set_dirty(True)` when appropriate.

Enums are `MaterialDomain`, `MaterialUsage`, `BlendMode`, `ShadingModel`,
`DecalWriteFlags`, `DerivativeMode`, `MaterialParameterType`, `Filter`, and
`AddressMode`; their members use the C++ spellings. `SampleState()` exposes
`filter`, `address_mode_u`, `address_mode_v`, and `address_mode_w`. Loaded
`Texture2D`, `Texture2DArray`, `Texture3D`, `TextureCube`, `Font`, and
`MaterialFunctionLibrary` objects are returned as typed object references.


## Input mappings

Create an `InputMapping` with `hyp.assets.create(path, hyp.InputMapping)` and
get its root object using `get_or_load_root_object()`. Controls are members of
`KeyboardKey`, `MouseButton`, `MouseAxis`, `GamepadButton`, or `GamepadAxis`;
member names match `Platform/Key.h`.

- `add_action(name, input, modifier=ActionModifier())` adds a binding.
- `add_axis_1d(name, source, modifier=Axis1DModifier())` accepts a control or
  `Axis1DComposite(positive, negative)`.
- `add_axis_2d(name, source, modifier=Axis2DModifier())` accepts
  `Axis2DComposite(x, y)`, with each component a control or `Axis1DComposite`.
- `actions`, `axes_1d`, and `axes_2d` are snapshots of entries with `name` and
  `bindings`; bindings expose `input` or `source`, and `modifier`. Repeated
  names add bindings to the same entry. Editing a snapshot does not update the
  mapping. `clear_actions()`, `clear_axes_1d()`, `clear_axes_2d()`, and `clear()`
  remove entries.

Modifier objects use engine defaults and have writable fields:
`ActionModifier`: `trigger_type` (`TriggerType.Press`, `Release`, `Hold`),
`modifier_mask`, `is_one_shot`, `axis_direction` (`AxisDirection.Positive` or
`Negative`), `axis_threshold`, `hold_time_threshold`; `Axis1DModifier`:
`invert`, `sensitivity`, `deadzone`; `Axis2DModifier`: `invert_x`, `invert_y`,
`enable_radial_clamp`, `sensitivity` (`float2`), `deadzone`. The input runtime
currently does not implement `is_one_shot` or `modifier_mask`. Changes do not
mark the asset dirty automatically; call `asset.set_dirty(True)` when needed.

```python
asset = hyp.assets.create("Project/Input/Controls", hyp.InputMapping)
mapping = asset.get_or_load_root_object()
mapping.add_action("Jump", hyp.KeyboardKey.Space)
mapping.add_axis_1d("MoveX", hyp.Axis1DComposite(hyp.KeyboardKey.D, hyp.KeyboardKey.A))
mapping.add_axis_2d("Move", hyp.Axis2DComposite(
    hyp.Axis1DComposite(hyp.KeyboardKey.D, hyp.KeyboardKey.A),
    hyp.Axis1DComposite(hyp.KeyboardKey.W, hyp.KeyboardKey.S)))
asset.save()
```

## Physics

Create a physics material with `hyp.assets.create(path, hyp.PhysicsMaterial)`. Its writable properties are `friction`, `restitution`, `density`, `friction_combine`, and `restitution_combine`. `CombineMode` values are `Average`, `Minimum`, `Multiply`, and `Maximum`. Mark assets dirty explicitly after changes.

`Collider` also exposes `linear_damping`, `angular_damping`, `layer`, `physics_material`, `center_of_mass_offset`, and `override_center_of_mass`. Damping setters clamp negative values to zero; `physics_material` accepts `None`. The center of mass offset is relative to the collider center and applies to dynamic bodies when overridden.

Collider subclasses expose: `BoxCollider.half_extent`; `SphereCollider.radius`; `CapsuleCollider` and `CylinderCollider` have `half_height` and `radius`; `PlaneCollider` has `normal`, `constant`, and `half_extent`; `ConvexHullCollider.hull` and `CompoundCollider.compound_collision` accept their corresponding object or `None`. `ConvexHull` exposes `convex_radius`, read-only `point_count`, and `set_points(list[float3])`. `CompoundCollision` is exposed as an object reference; editing its subshapes is not bound.

`Joint` exposes `collider` and `connected_collider` (both accept `None`; a missing connected collider means the static world). `FixedJoint` has no additional properties. `HingeJoint` has `anchor`, `connected_anchor`, `axis`, `min_angle`, and `max_angle` (degrees). `SpringJoint` has `anchor`, `connected_anchor`, `min_distance`, `max_distance`, `spring_frequency`, and `spring_damping`; negative distances use the initial anchor distance and non-positive frequency selects a hard limit. `PointJoint` has `anchor` and `connected_anchor`.
