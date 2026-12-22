cmake_minimum_required(VERSION 4.2.3)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/CMake")

# 必须在 project() 之前设置——vcpkg 的工具链文件是被 project() 触发加载的, 它在加载时
# 读取 VCPKG_MANIFEST_FEATURES 来决定装不装 python-bindings 这个可选 feature(python3
# 编译很慢, 大部分场景用不到)。option() 读到的是当前 CMake 缓存里的值, 每次 configure
# (包括 cmake-gui 里点 Configure)都会重新走一遍这段逻辑, 所以切换这个勾选框之后再点一次
# Configure 就能让 vcpkg 增量装上/卸掉对应依赖, 不需要命令行、也不需要清空 Build/ 重来。
option(HYP_ENABLE_PYTHON_BINDINGS "Build PythonBinding Python bindings and the Test project that embeds them (requires compiling python3 via vcpkg, which is slow)" ON)
if (HYP_ENABLE_PYTHON_BINDINGS)
    list(APPEND VCPKG_MANIFEST_FEATURES "python-bindings")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux"
   AND NOT DEFINED VCPKG_TARGET_TRIPLET AND "$ENV{VCPKG_DEFAULT_TRIPLET}" STREQUAL ""
   AND "$ENV{VCPKG_TARGET_TRIPLET}" STREQUAL ""
   AND NOT DEFINED CMAKE_SYSTEM_NAME AND NOT DEFINED CMAKE_SYSTEM_PROCESSOR
   AND NOT CMAKE_CROSSCOMPILING
   AND NOT DEFINED CMAKE_C_COMPILER_TARGET AND NOT DEFINED CMAKE_CXX_COMPILER_TARGET
   AND NOT DEFINED VCPKG_CHAINLOAD_TOOLCHAIN_FILE AND "$ENV{VCPKG_CHAINLOAD_TOOLCHAIN_FILE}" STREQUAL ""
   AND (NOT DEFINED CMAKE_TOOLCHAIN_FILE OR CMAKE_TOOLCHAIN_FILE MATCHES "(^|[/\\\\])vcpkg[.]cmake$")
   AND ("$ENV{CMAKE_TOOLCHAIN_FILE}" STREQUAL "" OR "$ENV{CMAKE_TOOLCHAIN_FILE}" MATCHES "(^|[/\\\\])vcpkg[.]cmake$"))
    execute_process(COMMAND uname -m
        RESULT_VARIABLE _hyp_uname_result OUTPUT_VARIABLE _hyp_host_arch
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_hyp_uname_result STREQUAL "0" AND _hyp_host_arch MATCHES "^(x86_64|amd64|AMD64)$")
        set(VCPKG_TARGET_TRIPLET "x64-linux-hyperengine" CACHE STRING "Vcpkg target triplet")
    endif()
endif()

if (POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

project ("HyperEngine")

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)

set(CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    # 开启多处理器编译
    add_compile_options(/MP)
endif()

# 引擎只用 Vulkan/WebGPU, 不需要 GLFW 自带的桌面 GL 头文件包含逻辑——不加这个宏的话
# <GLFW/glfw3.h> 默认会 #include <GL/gl.h>, 这个头文件在很多 Linux 发行版上并不
# 随系统自带(需要额外装 libgl-dev), 纯属不必要的系统依赖。
add_definitions(-DGLFW_INCLUDE_NONE)

include("${CMAKE_SOURCE_DIR}/CMake/DeployRuntimeTarget.cmake")
add_subdirectory("ThirdParty")
include(AddHypPlugin)

add_subdirectory("Source/Runtime")
add_subdirectory("Source/Plugins")
add_subdirectory("Source/Editor")
add_subdirectory("Source/Tool")

set(_runtime_consumers Editor AssetCreator AssetInspector Earth GSplat2 RenderTest Test PythonBindingDynamic)
set(_runtime_dirs "")
foreach(_consumer IN LISTS _runtime_consumers)
    if(TARGET ${_consumer})
        string(APPEND _runtime_dirs "$<TARGET_FILE_DIR:${_consumer}>\n")
        add_dependencies(${_consumer} PassShaders)
        if(UNIX AND NOT APPLE)
            set_target_properties(${_consumer} PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
        endif()
    endif()
endforeach()
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/RuntimeDestinations-$<CONFIG>.txt" CONTENT "${_runtime_dirs}")

