if (NOT HYP_ENABLE_PYTHON_BINDINGS)
    return()
endif()

file(GLOB_RECURSE HEADER_FILES "*.h")
file(GLOB_RECURSE SOURCE_FILES CONFIGURE_DEPENDS "*.cpp")

# Host/ 里的解释器宿主要用 pybind11::embed 和 Py_Initialize, 只属于嵌入式目标, 独立扩展模块不编译它。
file(GLOB_RECURSE HOST_SOURCE_FILES "Host/*.cpp")
set(BINDING_SOURCE_FILES ${SOURCE_FILES})
list(REMOVE_ITEM BINDING_SOURCE_FILES ${HOST_SOURCE_FILES})

set(AllFiles ${HEADER_FILES} ${SOURCE_FILES})

foreach(fileItem ${AllFiles})
    get_filename_component(PARENT_DIR "${fileItem}" DIRECTORY)
    string(REPLACE "${CMAKE_CURRENT_SOURCE_DIR}" "" GROUP "${PARENT_DIR}")
    string(REPLACE "/" "\\" GROUP "${GROUP}")
    set(GROUP "${GROUP}")
    source_group("${GROUP}" FILES "${fileItem}")
endforeach()

find_package(Python COMPONENTS Interpreter Development)
find_package(pybind11 CONFIG REQUIRED)

add_library(PythonBinding STATIC ${HEADER_FILES} ${SOURCE_FILES})
target_link_libraries(PythonBinding PRIVATE pybind11::embed Engine)

if (VCPKG_TARGET_TRIPLET)
    set(PYTHON_HOME_DIRECTORY "${PROJECT_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/tools/python3")
else()
    set(PYTHON_HOME_DIRECTORY "${PROJECT_BINARY_DIR}/vcpkg_installed/x64-windows/tools/python3")
endif()
target_compile_definitions(PythonBinding
    PUBLIC HYP_WITH_PYTHON=1
    PRIVATE BUILDING_EMBEDDED HYP_PYTHON_HOME="${PYTHON_HOME_DIRECTORY}")

Python_add_library(PythonBindingDynamic ${HEADER_FILES} ${BINDING_SOURCE_FILES})
target_link_libraries(PythonBindingDynamic PRIVATE pybind11::headers Engine)
set_target_properties(PythonBindingDynamic PROPERTIES OUTPUT_NAME HyperEngine)

# if(MSVC)
#    set_target_properties(PythonBindingDynamic PROPERTIES 
#        DEBUG_POSTFIX "_d"
#    )
# endif()

deploy_runtime(PythonBindingDynamic)
