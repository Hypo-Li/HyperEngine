#include <Core/Plugin/ImageDecoder.h>
#include <Core/Plugin/PluginHost.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <climits>
#include <cstring>

namespace
{
    using namespace hyp;

    constexpr ImageFormat kFormats8Bit[4] = {
        ImageFormat::R8_UNORM, ImageFormat::RG8_UNORM, ImageFormat::RGB8_UNORM, ImageFormat::RGBA8_UNORM
    };
    constexpr ImageFormat kFormats16Bit[4] = {
        ImageFormat::R16_UNORM, ImageFormat::RG16_UNORM, ImageFormat::RGB16_UNORM, ImageFormat::RGBA16_UNORM
    };

    bool getLayout(ImageFormat format, int& channels, bool& is16Bit)
    {
        for (int i = 0; i < 4; ++i)
        {
            if (format == kFormats8Bit[i])
            {
                channels = i + 1;
                is16Bit = false;
                return true;
            }
            if (format == kFormats16Bit[i])
            {
                channels = i + 1;
                is16Bit = true;
                return true;
            }
        }
        return false;
    }

    uint32_t readBigEndian32(const uint8_t* bytes)
    {
        return (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16)
            | (static_cast<uint32_t>(bytes[2]) << 8) | static_cast<uint32_t>(bytes[3]);
    }

    // 通道数由 IHDR 的颜色类型和是否有 tRNS 块决定, 不依赖 stbi_info
    bool probePng(const uint8_t* data, size_t size, ImageInfo* outInfo)
    {
        constexpr uint8_t kSignature[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        constexpr size_t kHeaderEnd = 33;
        if (size < kHeaderEnd || std::memcmp(data, kSignature, sizeof(kSignature)) != 0)
            return false;
        if (readBigEndian32(data + 8) != 13 || std::memcmp(data + 12, "IHDR", 4) != 0)
            return false;

        const uint32_t width = readBigEndian32(data + 16);
        const uint32_t height = readBigEndian32(data + 20);
        const uint8_t bitDepth = data[24];
        const uint8_t colorType = data[25];
        if (width == 0 || height == 0 || width > INT_MAX || height > INT_MAX)
            return false;

        uint32_t channels;
        switch (colorType)
        {
        case 0:
            channels = 1;
            break;
        case 2:
        case 3:
            channels = 3;
            break;
        case 4:
            channels = 2;
            break;
        case 6:
            channels = 4;
            break;
        default:
            return false;
        }

        bool hasTransparency = false;
        size_t offset = kHeaderEnd;
        while (offset + 8 <= size)
        {
            const uint32_t length = readBigEndian32(data + offset);
            const uint8_t* type = data + offset + 4;
            if (std::memcmp(type, "tRNS", 4) == 0)
            {
                hasTransparency = true;
                break;
            }
            if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0)
                break;
            if (size < offset + 12 || length > size - offset - 12)
                break;
            offset += 12 + static_cast<size_t>(length);
        }
        if (hasTransparency && colorType != 4 && colorType != 6)
            ++channels;

        *outInfo = ImageInfo{};
        outInfo->width = width;
        outInfo->height = height;
        outInfo->format = (bitDepth == 16 ? kFormats16Bit : kFormats8Bit)[channels - 1];
        return true;
    }

    class PngDecoder final : public IImageDecoder
    {
    public:
        bool probe(const uint8_t* data, size_t size, ImageInfo* outInfo) override
        {
            if (size == 0 || size > static_cast<size_t>(INT_MAX))
                return false;
            return probePng(data, size, outInfo);
        }

        bool decode(const uint8_t* data, size_t size, const ImageInfo& info, uint8_t* outPixels, size_t outCapacity) override
        {
            int channels = 0;
            bool is16Bit = false;
            if (size == 0 || size > static_cast<size_t>(INT_MAX) || !getLayout(info.format, channels, is16Bit))
                return false;
            if (info.depth != 1 || info.mipCount != 1 || info.layerCount != 1 || info.faceCount != 1)
                return false;

            const uint64_t byteSize = getImageByteSize(info);
            if (byteSize == 0 || byteSize > outCapacity)
                return false;

            int width = 0;
            int height = 0;
            int originalChannels = 0;
            void* pixels = is16Bit
                ? static_cast<void*>(stbi_load_16_from_memory(data, static_cast<int>(size), &width, &height, &originalChannels, channels))
                : static_cast<void*>(stbi_load_from_memory(data, static_cast<int>(size), &width, &height, &originalChannels, channels));
            if (!pixels)
                return false;

            const bool matches = width == static_cast<int>(info.width) && height == static_cast<int>(info.height);
            if (matches)
                std::memcpy(outPixels, pixels, static_cast<size_t>(byteSize));
            stbi_image_free(pixels);
            return matches;
        }

        void release() override
        {
            delete this;
        }
    };

    PngDecoder* gDecoder = nullptr;
}

extern "C"
{
    HYP_PLUGIN_EXPORT bool hypPluginLoad(const hyp::PluginHost* host)
    {
        if (!host || host->structSize < sizeof(hyp::PluginHost) || host->apiVersion != hyp::kPluginApiVersion || gDecoder)
            return false;

        auto* decoder = new PngDecoder();
        if (!host->registerInterface(host, hyp::kImageDecoderKind, hyp::kImageDecoderVersion, static_cast<hyp::IImageDecoder*>(decoder)))
        {
            decoder->release();
            return false;
        }
        gDecoder = decoder;
        return true;
    }

    HYP_PLUGIN_EXPORT void hypPluginUnload()
    {
        if (gDecoder)
        {
            gDecoder->release();
            gDecoder = nullptr;
        }
    }
}
