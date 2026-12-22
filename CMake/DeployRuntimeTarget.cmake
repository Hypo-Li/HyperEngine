function(deploy_runtime TARGET_NAME)
    find_package(glfw3 CONFIG REQUIRED)
    find_package(Dawn CONFIG REQUIRED)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DENGINE_FILE=$<TARGET_FILE:Engine>"
            "-DDEST_DIR=$<TARGET_FILE_DIR:${TARGET_NAME}>"
            "-DRUNTIME_DLLS=$<JOIN:$<TARGET_RUNTIME_DLLS:Engine>,|>"
            "-DSEARCH_DIRS=$<TARGET_FILE_DIR:glfw>|$<TARGET_FILE_DIR:dawn::webgpu_dawn>"
            -P "${CMAKE_SOURCE_DIR}/CMake/DeployRuntime.cmake"
        VERBATIM)
endfunction()
