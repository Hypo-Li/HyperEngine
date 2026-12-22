#include <Core/Plugin/ImageDecoder.h>
#include <Core/Plugin/PluginHost.h>

#include <tiffio.h>

#include <algorithm>
#include <climits>
#include <cstdarg>
#include <cstring>
#include <memory>
#include <vector>

namespace
{
    using namespace hyp;

    constexpr tmsize_t kMaxSingleAllocBytes = static_cast<tmsize_t>(256) * 1024 * 1024;
    constexpr uint16_t kUnknownPhotometric = UINT16_MAX;
    constexpr ImageFormat kNoFormat = static_cast<ImageFormat>(UINT32_MAX);

    constexpr uint8_t kSignatures[4][4] = {
        { 'I', 'I', 42, 0 }, { 'M', 'M', 0, 42 }, { 'I', 'I', 43, 0 }, { 'M', 'M', 0, 43 }
    };

    enum class SampleKind
    {
        Unsigned,
        Signed,
        Float,
    };

    struct NativeFormatRow
    {
        uint16_t bitsPerSample;
        SampleKind kind;
        ImageFormat formats[4];
    };

    constexpr NativeFormatRow kNativeFormatRows[] = {
        { 8, SampleKind::Unsigned, { ImageFormat::R8_UNORM, ImageFormat::RG8_UNORM, ImageFormat::RGB8_UNORM, ImageFormat::RGBA8_UNORM } },
        { 8, SampleKind::Signed, { ImageFormat::R8_SINT, kNoFormat, kNoFormat, kNoFormat } },
        { 16, SampleKind::Unsigned, { ImageFormat::R16_UNORM, ImageFormat::RG16_UNORM, ImageFormat::RGB16_UNORM, ImageFormat::RGBA16_UNORM } },
        { 16, SampleKind::Signed, { ImageFormat::R16_SINT, kNoFormat, kNoFormat, kNoFormat } },
        { 16, SampleKind::Float, { ImageFormat::R16_SFLOAT, kNoFormat, kNoFormat, ImageFormat::RGBA16_SFLOAT } },
        { 32, SampleKind::Unsigned, { ImageFormat::R32_UINT, kNoFormat, kNoFormat, kNoFormat } },
        { 32, SampleKind::Signed, { ImageFormat::R32_SINT, kNoFormat, kNoFormat, kNoFormat } },
        { 32, SampleKind::Float, { ImageFormat::R32_SFLOAT, ImageFormat::RG32_SFLOAT, ImageFormat::RGB32_SFLOAT, ImageFormat::RGBA32_SFLOAT } },
        { 64, SampleKind::Float, { ImageFormat::R64_SFLOAT, kNoFormat, kNoFormat, kNoFormat } },
    };

    struct MemoryStream
    {
        const uint8_t* data = nullptr;
        size_t size = 0;
        size_t position = 0;
    };

    tmsize_t readStream(thandle_t handle, void* buffer, tmsize_t count)
    {
        auto* stream = static_cast<MemoryStream*>(handle);
        if (count < 0)
            return -1;
        const size_t length = std::min(static_cast<size_t>(count), stream->size - stream->position);
        std::memcpy(buffer, stream->data + stream->position, length);
        stream->position += length;
        return static_cast<tmsize_t>(length);
    }

    tmsize_t writeStream(thandle_t, void*, tmsize_t)
    {
        return -1;
    }

    toff_t seekStream(thandle_t handle, toff_t offset, int whence)
    {
        auto* stream = static_cast<MemoryStream*>(handle);
        int64_t base;
        switch (whence)
        {
        case SEEK_SET:
            base = 0;
            break;
        case SEEK_CUR:
            base = static_cast<int64_t>(stream->position);
            break;
        case SEEK_END:
            base = static_cast<int64_t>(stream->size);
            break;
        default:
            return static_cast<toff_t>(-1);
        }

        const int64_t target = base + static_cast<int64_t>(offset);
        if (target < 0 || target > static_cast<int64_t>(stream->size))
            return static_cast<toff_t>(-1);
        stream->position = static_cast<size_t>(target);
        return static_cast<toff_t>(target);
    }

    int closeStream(thandle_t)
    {
        return 0;
    }

    toff_t sizeStream(thandle_t handle)
    {
        return static_cast<toff_t>(static_cast<MemoryStream*>(handle)->size);
    }

    int mapStream(thandle_t, void**, toff_t*)
    {
        return 0;
    }

    void unmapStream(thandle_t, void*, toff_t)
    {
    }

    int ignoreMessage(TIFF*, void*, const char*, const char*, va_list)
    {
        return 1;
    }

    struct TiffCloser
    {
        void operator()(TIFF* tiff) const
        {
            TIFFClose(tiff);
        }
    };

    using TiffPtr = std::unique_ptr<TIFF, TiffCloser>;

    TiffPtr openTiff(MemoryStream& stream)
    {
        TIFFOpenOptions* options = TIFFOpenOptionsAlloc();
        if (!options)
            return nullptr;
        TIFFOpenOptionsSetErrorHandlerExtR(options, ignoreMessage, nullptr);
        TIFFOpenOptionsSetWarningHandlerExtR(options, ignoreMessage, nullptr);
        TIFFOpenOptionsSetMaxSingleMemAlloc(options, kMaxSingleAllocBytes);
        TIFF* tiff = TIFFClientOpenExt(
            "memory", "rm", &stream, readStream, writeStream, seekStream, closeStream, sizeStream, mapStream, unmapStream, options);
        TIFFOpenOptionsFree(options);
        return TiffPtr(tiff);
    }

    bool hasTiffSignature(const uint8_t* data, size_t size)
    {
        if (size < sizeof(kSignatures[0]))
            return false;
        for (const auto& signature : kSignatures)
        {
            if (std::memcmp(data, signature, sizeof(signature)) == 0)
                return true;
        }
        return false;
    }

    struct TiffLayout
    {
        uint32_t width = 0;
        uint32_t height = 0;
        uint16_t bitsPerSample = 0;
        uint16_t samplesPerPixel = 0;
        uint16_t planarConfig = PLANARCONFIG_CONTIG;
        uint16_t orientation = ORIENTATION_TOPLEFT;
        bool native = false;
        ImageFormat format = ImageFormat::RGBA8_UNORM;

        bool isPlanar() const noexcept
        {
            return planarConfig == PLANARCONFIG_SEPARATE && samplesPerPixel > 1;
        }
    };

    bool getSampleKind(uint16_t sampleFormat, SampleKind& outKind)
    {
        switch (sampleFormat)
        {
        case SAMPLEFORMAT_UINT:
        case SAMPLEFORMAT_VOID:
            outKind = SampleKind::Unsigned;
            return true;
        case SAMPLEFORMAT_INT:
            outKind = SampleKind::Signed;
            return true;
        case SAMPLEFORMAT_IEEEFP:
            outKind = SampleKind::Float;
            return true;
        default:
            return false;
        }
    }

    ImageFormat findNativeFormat(uint16_t bitsPerSample, SampleKind kind, uint16_t samplesPerPixel)
    {
        for (const NativeFormatRow& row : kNativeFormatRows)
        {
            if (row.bitsPerSample == bitsPerSample && row.kind == kind)
                return row.formats[samplesPerPixel - 1];
        }
        return kNoFormat;
    }

    // 能按原样映射到 ImageFormat 的布局走 native, 其余交给 libtiff 的 RGBA8 转换
    bool readLayout(TIFF* tiff, TiffLayout& layout)
    {
        uint16_t sampleFormat = SAMPLEFORMAT_UINT;
        uint16_t photometric = kUnknownPhotometric;
        if (!TIFFGetField(tiff, TIFFTAG_IMAGEWIDTH, &layout.width) || !TIFFGetField(tiff, TIFFTAG_IMAGELENGTH, &layout.height))
            return false;
        TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &layout.bitsPerSample);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &layout.samplesPerPixel);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLEFORMAT, &sampleFormat);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_PLANARCONFIG, &layout.planarConfig);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_ORIENTATION, &layout.orientation);
        TIFFGetField(tiff, TIFFTAG_PHOTOMETRIC, &photometric);
        if (layout.width == 0 || layout.height == 0 || layout.width > INT_MAX || layout.height > INT_MAX)
            return false;

        layout.format = kNoFormat;
        SampleKind kind;
        const bool rawPhotometric = photometric == PHOTOMETRIC_MINISBLACK || photometric == PHOTOMETRIC_RGB;
        const bool upright = layout.orientation >= ORIENTATION_TOPLEFT && layout.orientation <= ORIENTATION_BOTLEFT;
        if (rawPhotometric && upright && layout.samplesPerPixel >= 1 && layout.samplesPerPixel <= 4 && getSampleKind(sampleFormat, kind))
            layout.format = findNativeFormat(layout.bitsPerSample, kind, layout.samplesPerPixel);

        layout.native = layout.format != kNoFormat;
        if (!layout.native)
        {
            char message[1024];
            if (!TIFFRGBAImageOK(tiff, message))
                return false;
            layout.format = ImageFormat::RGBA8_UNORM;
        }
        return true;
    }

    bool readRgba8(TIFF* tiff, const TiffLayout& layout, uint8_t* outPixels)
    {
        std::vector<uint32_t> raster(static_cast<size_t>(layout.width) * layout.height);
        if (!TIFFReadRGBAImageOriented(tiff, layout.width, layout.height, raster.data(), ORIENTATION_TOPLEFT, 0))
            return false;

        for (size_t i = 0; i < raster.size(); ++i)
        {
            outPixels[i * 4 + 0] = static_cast<uint8_t>(TIFFGetR(raster[i]));
            outPixels[i * 4 + 1] = static_cast<uint8_t>(TIFFGetG(raster[i]));
            outPixels[i * 4 + 2] = static_cast<uint8_t>(TIFFGetB(raster[i]));
            outPixels[i * 4 + 3] = static_cast<uint8_t>(TIFFGetA(raster[i]));
        }
        return true;
    }

    // planar 布局下 block 里只有 plane 这一个采样分量, 逐像素交错写回
    void storeBlock(
        const uint8_t* block,
        size_t blockStride,
        size_t columns,
        size_t rows,
        size_t x0,
        size_t y0,
        uint16_t plane,
        const TiffLayout& layout,
        uint8_t* outPixels
    )
    {
        const size_t sampleBytes = layout.bitsPerSample / 8;
        const size_t pixelBytes = sampleBytes * layout.samplesPerPixel;
        for (size_t row = 0; row < rows; ++row)
        {
            const uint8_t* source = block + row * blockStride;
            uint8_t* destination = outPixels + ((y0 + row) * layout.width + x0) * pixelBytes;
            if (!layout.isPlanar())
            {
                std::memcpy(destination, source, columns * pixelBytes);
                continue;
            }
            for (size_t column = 0; column < columns; ++column)
                std::memcpy(destination + column * pixelBytes + plane * sampleBytes, source + column * sampleBytes, sampleBytes);
        }
    }

    void applyOrientation(uint8_t* pixels, const TiffLayout& layout)
    {
        const size_t pixelBytes = static_cast<size_t>(layout.bitsPerSample / 8) * layout.samplesPerPixel;
        const size_t rowBytes = layout.width * pixelBytes;
        const bool flipX = layout.orientation == ORIENTATION_TOPRIGHT || layout.orientation == ORIENTATION_BOTRIGHT;
        const bool flipY = layout.orientation == ORIENTATION_BOTRIGHT || layout.orientation == ORIENTATION_BOTLEFT;

        if (flipY)
        {
            for (size_t row = 0; row < layout.height / 2; ++row)
                std::swap_ranges(pixels + row * rowBytes, pixels + (row + 1) * rowBytes, pixels + (layout.height - 1 - row) * rowBytes);
        }
        if (flipX)
        {
            for (size_t row = 0; row < layout.height; ++row)
            {
                uint8_t* rowPixels = pixels + row * rowBytes;
                for (size_t column = 0; column < layout.width / 2; ++column)
                    std::swap_ranges(
                        rowPixels + column * pixelBytes,
                        rowPixels + (column + 1) * pixelBytes,
                        rowPixels + (layout.width - 1 - column) * pixelBytes
                    );
            }
        }
    }

    bool readNative(TIFF* tiff, const TiffLayout& layout, uint8_t* outPixels)
    {
        const size_t sampleBytes = layout.bitsPerSample / 8;
        const size_t blockPixelBytes = layout.isPlanar() ? sampleBytes : sampleBytes * layout.samplesPerPixel;
        const uint16_t planeCount = layout.isPlanar() ? layout.samplesPerPixel : 1;

        if (TIFFIsTiled(tiff))
        {
            uint32_t tileWidth = 0;
            uint32_t tileHeight = 0;
            if (!TIFFGetField(tiff, TIFFTAG_TILEWIDTH, &tileWidth) || !TIFFGetField(tiff, TIFFTAG_TILELENGTH, &tileHeight))
                return false;

            const size_t tileStride = static_cast<size_t>(tileWidth) * blockPixelBytes;
            const uint64_t tileBytes = TIFFTileSize64(tiff);
            if (tileWidth == 0 || tileHeight == 0 || tileBytes < static_cast<uint64_t>(tileStride) * tileHeight
                || tileBytes > static_cast<uint64_t>(kMaxSingleAllocBytes))
                return false;

            std::vector<uint8_t> tile(static_cast<size_t>(tileBytes));
            for (size_t y0 = 0; y0 < layout.height; y0 += tileHeight)
            {
                for (size_t x0 = 0; x0 < layout.width; x0 += tileWidth)
                {
                    const size_t columns = std::min<size_t>(tileWidth, layout.width - x0);
                    const size_t rows = std::min<size_t>(tileHeight, layout.height - y0);
                    for (uint16_t plane = 0; plane < planeCount; ++plane)
                    {
                        if (TIFFReadTile(tiff, tile.data(), static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), 0, plane) < 0)
                            return false;
                        storeBlock(tile.data(), tileStride, columns, rows, x0, y0, plane, layout, outPixels);
                    }
                }
            }
        }
        else
        {
            const size_t expectedBytes = static_cast<size_t>(layout.width) * blockPixelBytes;
            const uint64_t scanlineBytes = TIFFScanlineSize64(tiff);
            if (scanlineBytes < expectedBytes || scanlineBytes > static_cast<uint64_t>(kMaxSingleAllocBytes))
                return false;

            std::vector<uint8_t> scanline(static_cast<size_t>(scanlineBytes));
            for (uint32_t row = 0; row < layout.height; ++row)
            {
                for (uint16_t plane = 0; plane < planeCount; ++plane)
                {
                    if (TIFFReadScanline(tiff, scanline.data(), row, plane) != 1)
                        return false;
                    storeBlock(scanline.data(), 0, layout.width, 1, 0, row, plane, layout, outPixels);
                }
            }
        }

        applyOrientation(outPixels, layout);
        return true;
    }

    class TiffDecoder final : public IImageDecoder
    {
    public:
        bool probe(const uint8_t* data, size_t size, ImageInfo* outInfo) override
        {
            if (!outInfo || !hasTiffSignature(data, size))
                return false;

            MemoryStream stream{ data, size, 0 };
            TiffPtr tiff = openTiff(stream);
            TiffLayout layout;
            if (!tiff || !readLayout(tiff.get(), layout))
                return false;

            *outInfo = ImageInfo{};
            outInfo->width = layout.width;
            outInfo->height = layout.height;
            outInfo->format = layout.format;
            return getImageByteSize(*outInfo) != 0;
        }

        bool decode(const uint8_t* data, size_t size, const ImageInfo& info, uint8_t* outPixels, size_t outCapacity) override
        {
            if (!hasTiffSignature(data, size) || info.depth != 1 || info.mipCount != 1 || info.layerCount != 1 || info.faceCount != 1)
                return false;

            const uint64_t byteSize = getImageByteSize(info);
            if (byteSize == 0 || byteSize > outCapacity)
                return false;

            MemoryStream stream{ data, size, 0 };
            TiffPtr tiff = openTiff(stream);
            TiffLayout layout;
            if (!tiff || !readLayout(tiff.get(), layout))
                return false;
            if (layout.width != info.width || layout.height != info.height || layout.format != info.format)
                return false;

            return layout.native ? readNative(tiff.get(), layout, outPixels) : readRgba8(tiff.get(), layout, outPixels);
        }

        void release() override
        {
            delete this;
        }
    };

    TiffDecoder* gDecoder = nullptr;
}

extern "C"
{
    HYP_PLUGIN_EXPORT bool hypPluginLoad(const hyp::PluginHost* host)
    {
        if (!host || host->structSize < sizeof(hyp::PluginHost) || host->apiVersion != hyp::kPluginApiVersion || gDecoder)
            return false;

        auto* decoder = new TiffDecoder();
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
