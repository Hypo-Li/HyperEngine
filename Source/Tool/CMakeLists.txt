include_directories(
    "${CMAKE_SOURCE_DIR}/ThirdParty"
    "${CMAKE_SOURCE_DIR}/Source/Runtime"
    "${CMAKE_SOURCE_DIR}/Source/Editor"
)

add_subdirectory("AssetCreator")
add_subdirectory("AssetInspector")

set_property(TARGET AssetCreator PROPERTY FOLDER "Tool")
set_property(TARGET AssetInspector PROPERTY FOLDER "Tool")
