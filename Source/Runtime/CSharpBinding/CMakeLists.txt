add_smart_library(CSharpBinding STATIC)
target_link_libraries(CSharpBinding PUBLIC Engine DotNetRuntime)

file(GLOB_RECURSE _managed_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Managed/*.cs")
list(FILTER _managed_sources EXCLUDE REGEX "/(bin|obj)/")
list(APPEND _managed_sources "${CMAKE_CURRENT_SOURCE_DIR}/Managed/HyperEngine.csproj")
set_source_files_properties(${_managed_sources} PROPERTIES HEADER_FILE_ONLY TRUE)
target_sources(CSharpBinding PRIVATE ${_managed_sources})
source_group("Managed" FILES ${_managed_sources})

add_custom_command(TARGET CSharpBinding POST_BUILD
    COMMAND dotnet build "${CMAKE_CURRENT_SOURCE_DIR}/Managed/HyperEngine.csproj"
        --configuration $<CONFIG>
        --property:BaseOutputPath="${CMAKE_CURRENT_BINARY_DIR}/Managed/bin/"
        --property:BaseIntermediateOutputPath="${CMAKE_CURRENT_BINARY_DIR}/Managed/obj/"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_BINARY_DIR}/Managed/bin/$<CONFIG>/net10.0"
        "$<TARGET_FILE_DIR:CSharpBinding>/HyperEngine"
    VERBATIM)

if (MSVC)
    target_compile_options(CSharpBinding PUBLIC /utf-8)
endif()
