find_package(unofficial-nethost CONFIG REQUIRED)

add_smart_library(DotNetRuntime STATIC)
target_link_libraries(DotNetRuntime
    PRIVATE
        Engine
        unofficial::nethost::nethost)

if (MSVC)
    target_compile_options(DotNetRuntime PUBLIC /utf-8)
endif()
