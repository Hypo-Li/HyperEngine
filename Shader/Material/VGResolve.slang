#define RESOLVE_VG 1
#define RESOLVE_GRAD 0
#include <Common/Defines.slang>
#undef MATERIAL_PIPELINE
#define MATERIAL_PIPELINE MATERIAL_PIPELINE_RESOLVE

#include <Common/Binding.slang>
#include <Common/VertexPositionOffset.slang>
#include <Common/MaterialIO.slang>
[MATERIAL_CONSTANTS]
[MATERIAL_RESOURCES]
[MATERIAL_IMPLEMENTATION]
#include <Material/ResolveShared.slang>
[VERTEX_LAYOUT_IMPLEMENTATION]
#include <Material/ResolveImplementation.slang>
