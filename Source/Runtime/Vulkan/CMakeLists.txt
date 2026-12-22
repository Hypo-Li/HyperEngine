add_smart_library(Vulkan OBJECT)

find_package(Vulkan REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)

target_link_libraries(Vulkan PUBLIC
    RHI
    Platform
    volk::volk
    GPUOpen::VulkanMemoryAllocator
)
