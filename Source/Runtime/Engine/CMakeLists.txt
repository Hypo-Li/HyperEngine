add_smart_library(Engine SHARED)

find_package(Jolt CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(Dawn CONFIG REQUIRED)

foreach(_shared_dependency glfw dawn::webgpu_dawn)
    get_target_property(_dependency_type ${_shared_dependency} TYPE)
    if(NOT _dependency_type STREQUAL "SHARED_LIBRARY")
        message(WARNING "${_shared_dependency} is static; Runtime and its consumers require a shared build to share its state")
    endif()
endforeach()

target_link_libraries(Engine
    PRIVATE Core Platform RHI Vulkan WebGPU RenderBase Renderer Jolt::Jolt
    PUBLIC glm::glm-header-only nlohmann_json::nlohmann_json glfw
)
target_include_directories(Engine PUBLIC
    "${CMAKE_SOURCE_DIR}/Source/Runtime"
    "${CMAKE_BINARY_DIR}/GeneratedShaders/$<CONFIG>"
)
target_compile_definitions(Engine PUBLIC HYP_RUNTIME_SHARED)
set_target_properties(Engine PROPERTIES OUTPUT_NAME HyperEngine)
add_dependencies(Engine PassShaders)
if(MSVC)
    target_compile_options(Engine PUBLIC /utf-8)
endif()
if(UNIX AND NOT APPLE)
    set_target_properties(Engine PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
endif()
add_custom_command(TARGET Engine POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        "-DENGINE_FILE=$<TARGET_FILE:Engine>"
        "-DDEST_LIST=${CMAKE_BINARY_DIR}/RuntimeDestinations-$<CONFIG>.txt"
        "-DRUNTIME_DLLS=$<JOIN:$<TARGET_RUNTIME_DLLS:Engine>,|>"
        "-DSEARCH_DIRS=$<TARGET_FILE_DIR:glfw>|$<TARGET_FILE_DIR:dawn::webgpu_dawn>"
        -P "${CMAKE_SOURCE_DIR}/CMake/DeployRuntime.cmake"
    VERBATIM)
