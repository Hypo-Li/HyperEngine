#define RESOLVE_VG 1
#define RESOLVE_GRAD 1
#include <Common/Defines.slang>
#undef MATERIAL_PIPELINE
#define MATERIAL_PIPELINE MATERIAL_PIPELINE_RESOLVE

#include <Common/Grad.slang>

#define BINDLESS_TEXTURE2D(index) GradTexture2D(BindlessTexture2Ds[index])
#define BINDLESS_TEXTURE2D_ARRAY(index) GradTexture2DArray(BindlessTexture2DArrays[index])
#define BINDLESS_TEXTURE3D(index) GradTexture3D(BindlessTexture3Ds[index])
#define BINDLESS_TEXTURE_CUBE(index) GradTextureCube(BindlessTextureCubes[index])
#include <Common/Binding.slang>

[MATERIAL_CONSTANTS]

#define float GradFloat
#define float2 GradFloat2
#define float3 GradFloat3
#define float4 GradFloat4
#define float2x2 GradFloat2x2
#define float2x3 GradFloat2x3
#define float2x4 GradFloat2x4
#define float3x2 GradFloat3x2
#define float3x3 GradFloat3x3
#define float3x4 GradFloat3x4
#define float4x2 GradFloat4x2
#define float4x3 GradFloat4x3
#define float4x4 GradFloat4x4
#define WorldCoord GradWorldCoord
#define Texture2D GradTexture2D
#define Texture2DArray GradTexture2DArray
#define Texture3D GradTexture3D
#define TextureCube GradTextureCube

#include <Common/VertexPositionOffset.slang>
#include <Common/MaterialIO.slang>
[MATERIAL_RESOURCES]
[MATERIAL_IMPLEMENTATION]

#include <Material/ResolveShared.slang>

#undef TextureCube
#undef Texture3D
#undef Texture2DArray
#undef Texture2D
#undef WorldCoord
#undef float4x4
#undef float4x3
#undef float4x2
#undef float3x4
#undef float3x3
#undef float3x2
#undef float2x4
#undef float2x3
#undef float2x2
#undef float4
#undef float3
#undef float2
#undef float

[VERTEX_LAYOUT_IMPLEMENTATION]
#include <Material/ResolveImplementation.slang>
