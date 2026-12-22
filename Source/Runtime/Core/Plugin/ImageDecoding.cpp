#include "ImageDecoding.h"
#include "PluginManager.h"

#include <utility>

namespace hyp
{
    namespace
    {
        constexpr uint64_t kMaxDecodedImageBytes = 1ull << 30;
    }

    bool decodeImage(std::span<const uint8_t> data, DecodedImage& outImage, std::string_view formatKey)
    {
        PluginManager::get().request(kImageDecoderKind, formatKey);

        bool decoded = false;
        PluginManager::get().visitInterfaces(kImageDecoderKind, kImageDecoderVersion, [&](void* object)
        {
            auto* decoder = static_cast<IImageDecoder*>(object);

            ImageInfo info;
            if (!decoder->probe(data.data(), data.size(), &info))
                return false;

            const uint64_t byteSize = getImageByteSize(info);
            if (byteSize == 0 || byteSize > kMaxDecodedImageBytes)
                return false;

            std::vector<uint8_t> pixels(static_cast<size_t>(byteSize));
            if (!decoder->decode(data.data(), data.size(), info, pixels.data(), pixels.size()))
                return false;

            outImage.info = info;
            outImage.pixels = std::move(pixels);
            decoded = true;
            return true;
        });
        return decoded;
    }
}
