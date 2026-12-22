#include <Core/Plugin/ImageDecoder.h>
#include <Core/Plugin/PluginHost.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <climits>
#include <cstring>

namespace
{
    using namespace hyp;

    class JpegDecoder final : public IImageDecoder
    {
    public:
        bool probe(const uint8_t* data, size_t size, ImageInfo* outInfo) override
        {
            if (size == 0 || size > static_cast<size_t>(INT_MAX))
                return false;

            int width = 0;
            int height = 0;
            int channels = 0;
            if (!stbi_info_from_memory(data, static_cast<int>(size), &width, &height, &channels) || width <= 0 || height <= 0)
                return false;
            if (channels != 1 && channels != 3)
                return false;

            *outInfo = ImageInfo{};
            outInfo->width = static_cast<uint32_t>(width);
            outInfo->height = static_cast<uint32_t>(height);
            outInfo->format = channels == 1 ? ImageFormat::R8_UNORM : ImageFormat::RGB8_UNORM;
            return true;
        }

        bool decode(const uint8_t* data, size_t size, const ImageInfo& info, uint8_t* outPixels, size_t outCapacity) override
        {
            if (size == 0 || size > static_cast<size_t>(INT_MAX))
                return false;
            if (info.format != ImageFormat::R8_UNORM && info.format != ImageFormat::RGB8_UNORM)
                return false;
            if (info.depth != 1 || info.mipCount != 1 || info.layerCount != 1 || info.faceCount != 1)
                return false;

            const uint64_t byteSize = getImageByteSize(info);
            if (byteSize == 0 || byteSize > outCapacity)
                return false;

            int width = 0;
            int height = 0;
            int originalChannels = 0;
            const int requestedChannels = info.format == ImageFormat::R8_UNORM ? 1 : 3;
            stbi_uc* pixels = stbi_load_from_memory(data, static_cast<int>(size), &width, &height, &originalChannels, requestedChannels);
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

    JpegDecoder* gDecoder = nullptr;
}

extern "C"
{
    HYP_PLUGIN_EXPORT bool hypPluginLoad(const hyp::PluginHost* host)
    {
        if (!host || host->structSize < sizeof(hyp::PluginHost) || host->apiVersion != hyp::kPluginApiVersion || gDecoder)
            return false;

        auto* decoder = new JpegDecoder();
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
