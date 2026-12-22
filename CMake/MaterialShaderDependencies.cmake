# Valid built-in renderTag x VertexLayoutType matrix (X = generate, - = unused):
#                 Static Skeletal Quad Decal Spline Globe
# Opaque             X      X      X     -     X      X
# Translucent        X      X      X     -     X      X
# ShadowDepth        X      X      X     -     X      X
# DepthOnly          X      X      X     -     X      X
# CardCapture        X      -      -     -     -      -
# SkyBackground      X      -      -     -     -      -
# Decal              -      -      -     X     -      -
# VGResolve          X      -      -     -     -      -
# VGResolveGrad      X      -      -     -     -      -
# HitTest            X      X      X     -     X      X
#
# CardCapture currently captures only StaticMeshRenderProxy. SkyBackground uses
# a procedural full-screen triangle but its caller passes Static_Mesh.
# DepthOnly is reserved (no current shader request); it aliases ShadowDepth.
# Other '-' entries describe normal renderer routes, not a generic API ban.
# Keep this matrix synchronized with RenderTagRegistry, passes and VertexLayout.
# Dependencies must not vary with material macros/attribute masks: keep includes
# unconditional. MATERIAL_PIPELINE is fixed by each template, so its conditional
# MaterialBuiltins include is resolved by Slang without enumerating material macros.
# Hash original dependency files once each, then reuse their hashes across rows.
# Slang resolves includes; this generator never guesses dependencies with regex.

set(HYP_MATERIAL_DEPENDENCY_ROWS
    "Opaque|Static_Mesh,Skeletal_Mesh,Quad,Spline_Mesh,Globe"
    "Translucent|Static_Mesh,Skeletal_Mesh,Quad,Spline_Mesh,Globe"
    "ShadowDepth|Static_Mesh,Skeletal_Mesh,Quad,Spline_Mesh,Globe"
    "CardCapture|Static_Mesh"
    "SkyBackground|Static_Mesh"
    "VolumetricCloud|Static_Mesh"
    "Decal|Decal"
    "VGResolve|Static_Mesh"
    "VGResolveGrad|Static_Mesh"
    "VGRasterMasked|Static_Mesh"
    "VGRasterMaskedDepthOnly|Static_Mesh"
    "VGRasterMaskedMesh|Static_Mesh"
    "VGRasterMaskedMeshDepthOnly|Static_Mesh"
    "HitTest|Static_Mesh,Skeletal_Mesh,Quad,Spline_Mesh,Globe"
)

if(CMAKE_SCRIPT_MODE_FILE)
    return()
endif()

set(HYP_MATERIAL_DEPENDENCY_HEADER "${CMAKE_BINARY_DIR}/GeneratedShaders/MaterialDependencyHashes.generated.h")
# Also watch additions/removals and conditional dependencies. This conservative
# build trigger does not make unrelated files part of a template's content hash.
file(GLOB_RECURSE HYP_MATERIAL_SHADER_INPUTS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/Shader/*.slang")
add_custom_command(
    OUTPUT "${HYP_MATERIAL_DEPENDENCY_HEADER}.stamp"
    BYPRODUCTS "${HYP_MATERIAL_DEPENDENCY_HEADER}"
    COMMAND "${CMAKE_COMMAND}"
        "-DSLANGC=${SLANGC_EXECUTABLE}"
        "-DSHADER_DIR=${CMAKE_SOURCE_DIR}/Shader"
        "-DOUTPUT=${HYP_MATERIAL_DEPENDENCY_HEADER}"
        "-DSPIRV_VERSION=${HYP_SPIRV_VERSION}"
        -P "${CMAKE_SOURCE_DIR}/CMake/GenerateMaterialDependencyHashes.cmake"
    COMMAND "${CMAKE_COMMAND}" -E touch "${HYP_MATERIAL_DEPENDENCY_HEADER}.stamp"
    DEPENDS ${HYP_MATERIAL_SHADER_INPUTS} "${SLANGC_EXECUTABLE}"
        "${CMAKE_CURRENT_LIST_FILE}"
        "${CMAKE_SOURCE_DIR}/CMake/GenerateMaterialDependencyHashes.cmake"
    COMMENT "Resolving material shader dependencies and generating content hashes"
    VERBATIM
)
add_custom_target(MaterialShaderDependencies DEPENDS "${HYP_MATERIAL_DEPENDENCY_HEADER}.stamp")
add_dependencies(RenderBase MaterialShaderDependencies)
target_include_directories(RenderBase PRIVATE "${CMAKE_BINARY_DIR}/GeneratedShaders")
