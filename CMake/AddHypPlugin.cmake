# plugin.json 里的 apiVersion 只取自 PluginHost.h
file(STRINGS "${CMAKE_SOURCE_DIR}/Source/Runtime/Core/Plugin/PluginHost.h" HYP_PLUGIN_API_LINE REGEX "kPluginApiVersion = [0-9]+")
string(REGEX REPLACE ".*kPluginApiVersion = ([0-9]+).*" "\\1" HYP_PLUGIN_API_VERSION "${HYP_PLUGIN_API_LINE}")

# 插件输出到 <构建目录>/Plugins/<配置>/<插件名>/, plugin.json 也生成在这里
function(add_hyp_plugin PLUGIN_NAME)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "LOAD_AT_STARTUP" "KIND;KIND_VERSION" "SOURCES;KEYS")

    if (NOT ARG_KIND OR NOT ARG_KIND_VERSION OR NOT ARG_SOURCES)
        message(FATAL_ERROR "add_hyp_plugin(${PLUGIN_NAME}): KIND, KIND_VERSION and SOURCES are required")
    endif()

    set(PLUGIN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/Plugins/$<CONFIG>/${PLUGIN_NAME}")

    add_library(${PLUGIN_NAME} SHARED ${ARG_SOURCES})
    set_target_properties(${PLUGIN_NAME} PROPERTIES
        PREFIX ""
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        RUNTIME_OUTPUT_DIRECTORY "${PLUGIN_OUTPUT_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${PLUGIN_OUTPUT_DIR}"
        FOLDER "Plugins"
    )
    target_include_directories(${PLUGIN_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/Source/Runtime")
    if (MSVC)
        target_compile_options(${PLUGIN_NAME} PRIVATE /utf-8)
    endif()

    set(KEY_ITEMS "")
    foreach (KEY IN LISTS ARG_KEYS)
        list(APPEND KEY_ITEMS "\"${KEY}\"")
    endforeach()
    list(JOIN KEY_ITEMS ", " KEYS_JSON)

    if (ARG_LOAD_AT_STARTUP)
        set(STARTUP_JSON "true")
    else()
        set(STARTUP_JSON "false")
    endif()

    set(MANIFEST_CONTENT "{
  \"name\": \"${PLUGIN_NAME}\",
  \"apiVersion\": ${HYP_PLUGIN_API_VERSION},
  \"loadAtStartup\": ${STARTUP_JSON},
  \"provides\": [
    { \"kind\": \"${ARG_KIND}\", \"version\": ${ARG_KIND_VERSION}, \"keys\": [${KEYS_JSON}] }
  ]
}
")
    file(GENERATE OUTPUT "${PLUGIN_OUTPUT_DIR}/plugin.json" CONTENT "${MANIFEST_CONTENT}")
endfunction()

# 把指定插件的整个输出目录拷到 TARGET_NAME 输出目录下的 Plugins/<插件名>/
function(deploy_hyp_plugins TARGET_NAME)
    foreach (PLUGIN_NAME IN LISTS ARGN)
        add_dependencies(${TARGET_NAME} ${PLUGIN_NAME})
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_BINARY_DIR}/Plugins/$<CONFIG>/${PLUGIN_NAME}"
                "$<TARGET_FILE_DIR:${TARGET_NAME}>/Plugins/${PLUGIN_NAME}"
        )
    endforeach()
endfunction()
