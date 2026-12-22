# slang 通过 dlopen 加载内部模块, 这些库不会全部出现在链接依赖中。
# ispc_texcomp 也由使用它的目标单独部署; Engine 的共享依赖由 DeployRuntime.cmake 处理。
function(copy_linux_runtime_deps TARGET_NAME)
    if(VCPKG_TARGET_TRIPLET)
        set(_runtime_triplet "${VCPKG_TARGET_TRIPLET}")
    else()
        set(_runtime_triplet "x64-linux")
    endif()
    set(SLANG_LIB_DIR "$<IF:$<CONFIG:Debug>,${CMAKE_BINARY_DIR}/vcpkg_installed/${_runtime_triplet}/debug/lib,${CMAKE_BINARY_DIR}/vcpkg_installed/${_runtime_triplet}/lib>")

    set_target_properties(${TARGET_NAME} PROPERTIES
        BUILD_WITH_INSTALL_RPATH TRUE
        INSTALL_RPATH "$ORIGIN"
    )

    add_custom_command(
        TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DSLANG_LIB_DIR=${SLANG_LIB_DIR}"
            "-DISPC_SO=${CMAKE_SOURCE_DIR}/ThirdParty/ispc_texcomp/linux/libispc_texcomp.so"
            "-DDEST_DIR=$<TARGET_FILE_DIR:${TARGET_NAME}>"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CopyLinuxRuntimeDepsImpl.cmake"
        COMMENT "Copying runtime shared libraries ($<CONFIG>) next to ${TARGET_NAME}..."
        VERBATIM
    )
endfunction()
