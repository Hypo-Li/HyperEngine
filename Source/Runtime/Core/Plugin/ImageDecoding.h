#pragma once
#include <Core/Common/Api.h>
#include "ImageDecoder.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace hyp
{
    struct DecodedImage
    {
        ImageInfo info;
        std::vector<uint8_t> pixels;
    };

    // formatKey 为空时会加载所有解码插件逐个尝试
    HYP_API bool decodeImage(std::span<const uint8_t> data, DecodedImage& outImage, std::string_view formatKey = {});
}
