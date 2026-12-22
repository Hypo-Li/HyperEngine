add_smart_library(WebGPU OBJECT)

find_package(Dawn CONFIG REQUIRED)

target_link_libraries(WebGPU PUBLIC
    RHI
    Platform
    dawn::webgpu_dawn
)
