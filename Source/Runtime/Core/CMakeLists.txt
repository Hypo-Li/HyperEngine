find_package(spdlog CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(xxHash CONFIG REQUIRED)
find_package(zstd CONFIG REQUIRED)

add_smart_library(Core OBJECT)

target_link_libraries(Core PUBLIC
    Platform
    spdlog::spdlog
    glm::glm-header-only
    nlohmann_json::nlohmann_json
    xxHash::xxhash
)

target_link_libraries(Core PRIVATE
    zstd::libzstd
)

if (LINUX)
    # Core/Common/Guid.cpp 在 Linux 下用 uuid_generate() 生成 GUID(<uuid/uuid.h>)。
    # libuuid 由 vcpkg manifest 显式安装；使用其 CMake config target 可避免 pkg-config
    # 的 include/uuid 路径与代码中的 <uuid/uuid.h> 包含方式不匹配。
    find_package(unofficial-libuuid CONFIG REQUIRED)
    target_link_libraries(Core PUBLIC unofficial::UUID::uuid)
endif()

if (MSVC)
    target_compile_options(Core PUBLIC /utf-8)
endif()
