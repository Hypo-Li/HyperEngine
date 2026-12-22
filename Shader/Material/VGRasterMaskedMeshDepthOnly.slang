#define VG_DEPTH_ONLY 1
#define VG_MESH_SHADER 1
#include <Common/Defines.slang>
#undef MATERIAL_PIPELINE
#define MATERIAL_PIPELINE MATERIAL_PIPELINE_RASTER

#include <Common/Binding.slang>
#include <Common/VertexPositionOffset.slang>
#include <Common/MaterialIO.slang>
[MATERIAL_CONSTANTS]
[MATERIAL_RESOURCES]
[MATERIAL_IMPLEMENTATION]
[VERTEX_LAYOUT_IMPLEMENTATION]
#include <Material/VGRasterMaskedCommon.slang>
