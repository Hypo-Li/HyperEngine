file(GLOB_RECURSE HEADER_FILES "*.h")
file(GLOB_RECURSE SOURCE_FILES "*.cpp")

set(AllFiles ${HEADER_FILES} ${SOURCE_FILES})

foreach(fileItem ${AllFiles})
    get_filename_component(PARENT_DIR "${fileItem}" DIRECTORY)
    string(REPLACE "${CMAKE_CURRENT_SOURCE_DIR}" "" GROUP "${PARENT_DIR}")
    string(REPLACE "/" "\\" GROUP "${GROUP}")
    set(GROUP "${GROUP}")
    source_group("${GROUP}" FILES "${fileItem}")
endforeach()

add_executable(AssetInspector ${HEADER_FILES} ${SOURCE_FILES})

target_link_libraries(AssetInspector PRIVATE Engine HypImGui)

if (WIN32)
    set(SLANG_DLL "$<IF:$<CONFIG:Debug>,${PROJECT_BINARY_DIR}/vcpkg_installed/x64-windows/debug/bin/slang-glslang.dll,${PROJECT_BINARY_DIR}/vcpkg_installed/x64-windows/bin/slang-glslang.dll>")

    add_custom_command(
        TARGET AssetInspector POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SLANG_DLL}" "$<TARGET_FILE_DIR:AssetInspector>"
        COMMENT "Copying runtime dlls ($<CONFIG>) to build directory..."
    )
elseif (LINUX)
    copy_linux_runtime_deps(AssetInspector)
endif()

generate_dev_config(AssetInspector)

deploy_runtime(AssetInspector)
