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

add_executable(AssetCreator ${HEADER_FILES} ${SOURCE_FILES})

# 纹理解码使用本地 stb_image 实现，符号为内部链接，避免与 AssetInterchange 冲突。
# tinyexr 是预编译库，只链接不能自己定义实现宏。
find_package(tinyexr CONFIG REQUIRED)
find_path(STB_INCLUDE_DIRS "stb_image.h")
target_include_directories(AssetCreator PRIVATE ${STB_INCLUDE_DIRS})

# Engine 启动时需要 IShaderCompiler 服务, 烘焙 mip 需要 ITextureUtility 服务, 和 RenderTest 一致。
# Mesh Card 烘焙要 IMeshUtility(实现只在编辑期工具链 MeshUtility 里), 头文件按 Source/Editor 根包含。
target_include_directories(AssetCreator PRIVATE "${CMAKE_SOURCE_DIR}/Source/Editor")
target_link_libraries(AssetCreator PRIVATE Engine AssetInterchange ShaderCompiler TextureUtility MeshUtility FontUtility unofficial::tinyexr::tinyexr)

if (WIN32)
    # 见 Source/Test/RenderTest/CMakeLists.txt 里的同款注释。
    set(SLANG_DLL "$<IF:$<CONFIG:Debug>,${PROJECT_BINARY_DIR}/vcpkg_installed/x64-windows/debug/bin/slang-glslang.dll,${PROJECT_BINARY_DIR}/vcpkg_installed/x64-windows/bin/slang-glslang.dll>")

    set(ISPC_DLL "$<IF:$<CONFIG:Debug>,${CMAKE_SOURCE_DIR}/ThirdParty/ispc_texcomp/debug/bin/ispc_texcomp.dll,${CMAKE_SOURCE_DIR}/ThirdParty/ispc_texcomp/bin/ispc_texcomp.dll>")

    add_custom_command(
        TARGET AssetCreator POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SLANG_DLL}" "$<TARGET_FILE_DIR:AssetCreator>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ISPC_DLL}" "$<TARGET_FILE_DIR:AssetCreator>"
        COMMENT "Copying runtime dlls ($<CONFIG>) to build directory..."
    )
elseif (LINUX)
    copy_linux_runtime_deps(AssetCreator)
endif()

generate_dev_config(AssetCreator)

deploy_runtime(AssetCreator)
