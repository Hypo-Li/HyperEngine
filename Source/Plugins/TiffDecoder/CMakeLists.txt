find_package(TIFF REQUIRED)

add_hyp_plugin(TiffDecoder
    KIND hyp.ImageDecoder
    KIND_VERSION 1
    KEYS tif tiff
    SOURCES TiffDecoder.cpp
)
target_link_libraries(TiffDecoder PRIVATE TIFF::TIFF)
