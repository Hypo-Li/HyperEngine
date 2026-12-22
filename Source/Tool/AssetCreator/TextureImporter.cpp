#include "TextureImporter.h"

#include <Core/Common/Float16.h>
#include <TextureUtility/Mipmap.h>
#include <TextureUtility/TextureUtility.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

// tinyexr's implementation is precompiled into tinyexr.lib; never define TINYEXR_IMPLEMENTATION here.
#include <tinyexr.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

namespace hyp::tool
{
    namespace
    {
        struct DecodedImage
        {
            std::vector<uint8_t> pixels;
            uint32_t width = 0;
            uint32_t height = 0;
            PixelFormat format = PixelFormat::RGBA8_UNORM;
            bool isHdr = false;
        };

        PixelFormat channelsToPixelFormat(int channels)
        {
            switch (channels)
            {
            case 1: return PixelFormat::R8_UNORM;
            case 2: return PixelFormat::RG8_UNORM;
            case 3: return PixelFormat::RGB8_UNORM;
            default: return PixelFormat::RGBA8_UNORM;
            }
        }

        bool readFile(const std::filesystem::path& path, std::vector<uint8_t>& out)
        {
            std::ifstream stream(path, std::ios::binary);
            if (!stream)
                return false;
            out.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
            return !out.empty();
        }

        bool decode(const std::filesystem::path& path, DecodedImage& out, std::string& error)
        {
            std::vector<uint8_t> bytes;
            if (!readFile(path, bytes))
            {
                error = "cannot read '" + path.string() + "'";
                return false;
            }

            std::string extension = path.extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

            if (extension == ".exr")
            {
                float* pixels = nullptr;
                int width = 0;
                int height = 0;
                const char* message = nullptr;
                if (LoadEXRFromMemory(&pixels, &width, &height, bytes.data(), bytes.size(), &message) != TINYEXR_SUCCESS)
                {
                    error = std::string("EXR decode failed: ") + (message ? message : "unknown error");
                    if (message)
                        FreeEXRErrorMessage(message);
                    return false;
                }

                const size_t pixelCount = static_cast<size_t>(width) * height;
                out.pixels.resize(pixelCount * 4 * sizeof(float16));
                float16* destination = reinterpret_cast<float16*>(out.pixels.data());
                for (size_t i = 0; i < pixelCount * 4; ++i)
                    destination[i] = float32ToFloat16(pixels[i]);
                std::free(pixels);

                out.width = static_cast<uint32_t>(width);
                out.height = static_cast<uint32_t>(height);
                out.format = PixelFormat::RGBA16_SFLOAT;
                out.isHdr = true;
                return true;
            }

            int width = 0;
            int height = 0;
            int channels = 0;
            stbi_uc* pixels = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, STBI_default);
            if (!pixels)
            {
                error = std::string("image decode failed: ") + stbi_failure_reason();
                return false;
            }

            out.format = channelsToPixelFormat(channels);
            out.pixels.assign(pixels, pixels + static_cast<size_t>(width) * height * channels);
            out.width = static_cast<uint32_t>(width);
            out.height = static_cast<uint32_t>(height);
            out.isHdr = false;
            stbi_image_free(pixels);
            return true;
        }

        void discardAlphaChannel(DecodedImage& image)
        {
            const size_t pixelCount = static_cast<size_t>(image.width) * image.height;
            const uint32_t bytesPerChannel = getPixelSizeByFormat(image.format) / getPixelFormatChannels(image.format);
            std::vector<uint8_t> rgbPixels(pixelCount * 3 * bytesPerChannel);
            for (size_t i = 0; i < pixelCount; ++i)
                std::memcpy(&rgbPixels[i * 3 * bytesPerChannel], &image.pixels[i * 4 * bytesPerChannel], 3 * bytesPerChannel);
            image.pixels = std::move(rgbPixels);
            image.format = image.format == PixelFormat::RGBA16_SFLOAT ? PixelFormat::RGB16_SFLOAT : PixelFormat::RGB8_UNORM;
        }

        void expandGrayscale(DecodedImage& image)
        {
            const size_t pixelCount = static_cast<size_t>(image.width) * image.height;
            const uint32_t channels = getPixelFormatChannels(image.format);
            const bool hasAlpha = channels == 2;
            const uint32_t expandedChannels = hasAlpha ? 4 : 3;
            std::vector<uint8_t> expanded(pixelCount * expandedChannels);
            for (size_t i = 0; i < pixelCount; ++i)
            {
                const uint8_t gray = image.pixels[i * channels];
                expanded[i * expandedChannels + 0] = gray;
                expanded[i * expandedChannels + 1] = gray;
                expanded[i * expandedChannels + 2] = gray;
                if (hasAlpha)
                    expanded[i * expandedChannels + 3] = image.pixels[i * channels + 1];
            }
            image.pixels = std::move(expanded);
            image.format = hasAlpha ? PixelFormat::RGBA8_UNORM : PixelFormat::RGB8_UNORM;
        }

        void convertHalfFloatToUnorm8(DecodedImage& image, bool srgb)
        {
            const size_t pixelCount = static_cast<size_t>(image.width) * image.height;
            const uint32_t channels = getPixelFormatChannels(image.format);
            const float16* source = reinterpret_cast<const float16*>(image.pixels.data());
            std::vector<uint8_t> unorm(pixelCount * channels);
            for (size_t i = 0; i < pixelCount; ++i)
            {
                for (uint32_t c = 0; c < channels; ++c)
                {
                    const float linear = float16ToFloat32(source[i * channels + c]);
                    unorm[i * channels + c] = (srgb && c < 3)
                        ? ColorSpace::linearToSrgb(linear)
                        : static_cast<uint8_t>(std::round(std::clamp(linear, 0.0f, 1.0f) * 255.0f));
                }
            }
            image.pixels = std::move(unorm);
            image.format = channels == 4 ? PixelFormat::RGBA8_UNORM : PixelFormat::RGB8_UNORM;
        }
    }

    Texture2D* importTexture(const TextureSpec& spec, std::string& outError, Texture2D* existing)
    {
        DecodedImage image;
        if (!decode(spec.source, image, outError))
            return nullptr;

        const bool srgb = spec.srgb.value_or(!image.isHdr);
        const CompressionPreset preset = spec.compression.value_or(image.isHdr ? CompressionPreset::HDR : CompressionPreset::Default);

        if (spec.flipGreen && getPixelFormatChannels(image.format) < 2)
        {
            outError = "flipGreen needs a source with at least 2 channels";
            return nullptr;
        }

        if (spec.discardAlpha && pixelFormatHasAlpha(image.format))
            discardAlphaChannel(image);

        if (!image.isHdr && preset != CompressionPreset::Grayscale && getPixelFormatChannels(image.format) <= 2)
            expandGrayscale(image);

        const bool isHalfFloat = image.format == PixelFormat::RGB16_SFLOAT || image.format == PixelFormat::RGBA16_SFLOAT;
        if (spec.uncompressedHDR && !isHalfFloat)
        {
            outError = "hdr_uncompressed requires a half-float source";
            return nullptr;
        }
        if (isHalfFloat && preset != CompressionPreset::HDR && !spec.uncompressedHDR)
            convertHalfFloatToUnorm8(image, srgb);

        Texture2D* texture = existing ? existing : createObject<Texture2D>(nullptr);
        texture->initialize(image.width, image.height, image.format, spec.generateMips ? 0u : 1u);
        texture->setSRGB(srgb);
        texture->setCompressionPreset(preset);
        texture->setAlphaCoverageThresholds(float4(0.0f));
        texture->setFlipGreenChannel(spec.flipGreen);
        if (spec.sampler)
            texture->setSampleState(*spec.sampler);
        texture->setSourcePixels(std::move(image.pixels));
        texture->bakeMips();
        return texture;
    }

    Texture3D* importTexture3D(const TextureSpec& spec, std::string& outError)
    {
        std::vector<uint8_t> bytes;
        if (!readFile(spec.source, bytes) || bytes.size() < 148)
        {
            outError = "cannot read volume DDS '" + spec.source.string() + "'";
            return nullptr;
        }
        auto readU32 = [&](size_t offset)
        {
            uint32_t value;
            std::memcpy(&value, bytes.data() + offset, sizeof(value));
            return value;
        };
        const uint32_t width = readU32(16), height = readU32(12), depth = readU32(24);
        const uint32_t format = readU32(128);
        if (readU32(0) != 0x20534444 || readU32(4) != 124 || readU32(84) != 0x30315844 ||
            readU32(132) != 4 || readU32(140) != 1 || !width || !height || !depth)
        {
            outError = "expected a single 3D DDS with a DX10 header";
            return nullptr;
        }
        PixelFormat pixelFormat;
        uint32_t pixelSize;
        if (format == 91 || format == 87)
        {
            pixelFormat = PixelFormat::RGBA8_UNORM;
            pixelSize = 4;
        }
        else if (format == 10)
        {
            pixelFormat = PixelFormat::RGBA16_SFLOAT;
            pixelSize = 8;
        }
        else
        {
            outError = "unsupported 3D DDS format " + std::to_string(format);
            return nullptr;
        }
        const uint64_t dataSize = uint64_t(width) * height * depth * pixelSize;
        if (dataSize > bytes.size() - 148)
        {
            outError = "truncated 3D DDS pixel data";
            return nullptr;
        }
        std::vector<uint8_t> pixels(bytes.begin() + 148, bytes.begin() + 148 + static_cast<size_t>(dataSize));
        if (pixelSize == 4)
        {
            for (size_t i = 0; i < pixels.size(); i += 4)
                std::swap(pixels[i], pixels[i + 2]);
        }
        const bool srgb = spec.srgb.value_or(format == 91);
        const CompressionPreset preset = spec.compression.value_or(pixelSize == 8 ? CompressionPreset::HDR : CompressionPreset::Default);
        if (spec.uncompressedHDR && pixelSize != 8)
        {
            outError = "hdr_uncompressed requires a half-float source";
            return nullptr;
        }
        if (pixelSize == 8 && preset != CompressionPreset::HDR && !spec.uncompressedHDR)
        {
            const size_t componentCount = static_cast<size_t>(width) * height * depth * 4;
            std::vector<uint8_t> unorm(componentCount);
            for (size_t i = 0; i < componentCount; ++i)
            {
                float16 component;
                std::memcpy(&component, pixels.data() + i * sizeof(float16), sizeof(float16));
                const float linear = float16ToFloat32(component);
                unorm[i] = srgb && (i % 4) < 3 ? ColorSpace::linearToSrgb(linear)
                    : static_cast<uint8_t>(std::round(std::clamp(linear, 0.0f, 1.0f) * 255.0f));
            }
            pixels = std::move(unorm);
            pixelFormat = PixelFormat::RGBA8_UNORM;
        }
        Texture3D* texture = createObject<Texture3D>(nullptr);
        texture->initialize(width, height, depth, pixelFormat, spec.generateMips ? 0u : 1u);
        texture->setSRGB(srgb);
        texture->setCompressionPreset(preset);
        texture->setFlipGreenChannel(spec.flipGreen);
        if (spec.sampler)
            texture->setSampleState(*spec.sampler);
        texture->setSourcePixels(std::move(pixels));
        texture->bakeMips();
        return texture;
    }
}
