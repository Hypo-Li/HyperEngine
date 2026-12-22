add_smart_library(ScriptCompiler)
target_link_libraries(ScriptCompiler PUBLIC DotNetRuntime Engine)

file(GLOB_RECURSE _managed_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Managed/*.cs")
list(FILTER _managed_sources EXCLUDE REGEX "/(bin|obj)/")
list(APPEND _managed_sources "${CMAKE_CURRENT_SOURCE_DIR}/Managed/ScriptCompiler.Managed.csproj")
set_source_files_properties(${_managed_sources} PROPERTIES HEADER_FILE_ONLY TRUE)
target_sources(ScriptCompiler PRIVATE ${_managed_sources})
source_group("Managed" FILES ${_managed_sources})

add_custom_command(TARGET ScriptCompiler POST_BUILD
    COMMAND dotnet build "${CMAKE_CURRENT_SOURCE_DIR}/Managed/ScriptCompiler.Managed.csproj"
        --configuration $<CONFIG>
        --property:BaseOutputPath="${CMAKE_CURRENT_BINARY_DIR}/Managed/bin/"
        --property:BaseIntermediateOutputPath="${CMAKE_CURRENT_BINARY_DIR}/Managed/obj/"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_BINARY_DIR}/Managed/bin/$<CONFIG>/net10.0"
        "$<TARGET_FILE_DIR:ScriptCompiler>/ScriptCompiler.Managed"
    VERBATIM)

if (MSVC)
    target_compile_options(ScriptCompiler PUBLIC /utf-8)
endif()
