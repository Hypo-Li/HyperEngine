add_smart_library(HypImGui)

target_link_libraries (HypImGui PUBLIC
    Engine
    imgui
)

find_package(Vulkan REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(Dawn CONFIG REQUIRED)
target_link_libraries(HypImGui PRIVATE Vulkan::Headers GPUOpen::VulkanMemoryAllocator dawn::webgpu_dawn)
