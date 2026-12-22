find_path(STB_INCLUDE_DIRS "stb_image.h")

add_hyp_plugin(JpegDecoder
    KIND hyp.ImageDecoder
    KIND_VERSION 1
    KEYS jpeg jpg jpe
    SOURCES JpegDecoder.cpp
)
target_include_directories(JpegDecoder PRIVATE ${STB_INCLUDE_DIRS})
target_compile_definitions(JpegDecoder PRIVATE STBI_ONLY_JPEG STBI_NO_STDIO STBI_NO_FAILURE_STRINGS)
