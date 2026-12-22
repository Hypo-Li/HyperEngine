find_path(STB_INCLUDE_DIRS "stb_image.h")

add_hyp_plugin(PngDecoder
    KIND hyp.ImageDecoder
    KIND_VERSION 1
    KEYS png
    SOURCES PngDecoder.cpp
)
target_include_directories(PngDecoder PRIVATE ${STB_INCLUDE_DIRS})
target_compile_definitions(PngDecoder PRIVATE STBI_ONLY_PNG STBI_NO_STDIO STBI_NO_FAILURE_STRINGS)
