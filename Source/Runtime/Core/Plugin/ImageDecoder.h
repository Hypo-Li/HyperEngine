#pragma once
#include <cstddef>
#include <cstdint>

namespace hyp
{
    inline constexpr const char* kImageDecoderKind = "hyp.ImageDecoder";
    inline constexpr uint32_t kImageDecoderVersion = 1;

    // 枚举值是插件接口的一部分, 只能在末尾追加
#define HYP_IMAGE_FORMATS(X) \
    X(R8_UNORM, 1, 1, 1) \
    X(RG8_UNORM, 1, 1, 2) \
    X(RGB8_UNORM, 1, 1, 3) \
    X(RGBA8_UNORM, 1, 1, 4) \
    X(R8_SRGB, 1, 1, 1) \
    X(RG8_SRGB, 1, 1, 2) \
    X(RGB8_SRGB, 1, 1, 3) \
    X(RGBA8_SRGB, 1, 1, 4) \
    X(R8_UINT, 1, 1, 1) \
    X(R8_SINT, 1, 1, 1) \
    X(R16_UNORM, 1, 1, 2) \
    X(RG16_UNORM, 1, 1, 4) \
    X(RGB16_UNORM, 1, 1, 6) \
    X(RGBA16_UNORM, 1, 1, 8) \
    X(R16_UINT, 1, 1, 2) \
    X(R16_SINT, 1, 1, 2) \
    X(R16_SFLOAT, 1, 1, 2) \
    X(RGBA16_SFLOAT, 1, 1, 8) \
    X(R32_UINT, 1, 1, 4) \
    X(R32_SINT, 1, 1, 4) \
    X(R32_SFLOAT, 1, 1, 4) \
    X(RG32_SFLOAT, 1, 1, 8) \
    X(RGB32_SFLOAT, 1, 1, 12) \
    X(RGBA32_SFLOAT, 1, 1, 16) \
    X(R64_SFLOAT, 1, 1, 8) \
    X(BC1_RGB_UNORM, 4, 4, 8) \
    X(BC1_RGB_SRGB, 4, 4, 8) \
    X(BC1_RGBA_UNORM, 4, 4, 8) \
    X(BC1_RGBA_SRGB, 4, 4, 8) \
    X(BC2_UNORM, 4, 4, 16) \
    X(BC2_SRGB, 4, 4, 16) \
    X(BC3_UNORM, 4, 4, 16) \
    X(BC3_SRGB, 4, 4, 16) \
    X(BC4_UNORM, 4, 4, 8) \
    X(BC4_SNORM, 4, 4, 8) \
    X(BC5_UNORM, 4, 4, 16) \
    X(BC5_SNORM, 4, 4, 16) \
    X(BC6H_UFLOAT, 4, 4, 16) \
    X(BC6H_SFLOAT, 4, 4, 16) \
    X(BC7_UNORM, 4, 4, 16) \
    X(BC7_SRGB, 4, 4, 16) \
    X(ETC2_RGB8_UNORM, 4, 4, 8) \
    X(ETC2_RGB8_SRGB, 4, 4, 8) \
    X(ETC2_RGB8A1_UNORM, 4, 4, 8) \
    X(ETC2_RGB8A1_SRGB, 4, 4, 8) \
    X(ETC2_RGBA8_UNORM, 4, 4, 16) \
    X(ETC2_RGBA8_SRGB, 4, 4, 16) \
    X(EAC_R11_UNORM, 4, 4, 8) \
    X(EAC_R11_SNORM, 4, 4, 8) \
    X(EAC_RG11_UNORM, 4, 4, 16) \
    X(EAC_RG11_SNORM, 4, 4, 16) \
    X(ASTC_4x4_UNORM, 4, 4, 16) \
    X(ASTC_4x4_SRGB, 4, 4, 16) \
    X(ASTC_5x4_UNORM, 5, 4, 16) \
    X(ASTC_5x4_SRGB, 5, 4, 16) \
    X(ASTC_5x5_UNORM, 5, 5, 16) \
    X(ASTC_5x5_SRGB, 5, 5, 16) \
    X(ASTC_6x5_UNORM, 6, 5, 16) \
    X(ASTC_6x5_SRGB, 6, 5, 16) \
    X(ASTC_6x6_UNORM, 6, 6, 16) \
    X(ASTC_6x6_SRGB, 6, 6, 16) \
    X(ASTC_8x5_UNORM, 8, 5, 16) \
    X(ASTC_8x5_SRGB, 8, 5, 16) \
    X(ASTC_8x6_UNORM, 8, 6, 16) \
    X(ASTC_8x6_SRGB, 8, 6, 16) \
    X(ASTC_8x8_UNORM, 8, 8, 16) \
    X(ASTC_8x8_SRGB, 8, 8, 16) \
    X(ASTC_10x5_UNORM, 10, 5, 16) \
    X(ASTC_10x5_SRGB, 10, 5, 16) \
    X(ASTC_10x6_UNORM, 10, 6, 16) \
    X(ASTC_10x6_SRGB, 10, 6, 16) \
    X(ASTC_10x8_UNORM, 10, 8, 16) \
    X(ASTC_10x8_SRGB, 10, 8, 16) \
    X(ASTC_10x10_UNORM, 10, 10, 16) \
    X(ASTC_10x10_SRGB, 10, 10, 16) \
    X(ASTC_12x10_UNORM, 12, 10, 16) \
    X(ASTC_12x10_SRGB, 12, 10, 16) \
    X(ASTC_12x12_UNORM, 12, 12, 16) \
    X(ASTC_12x12_SRGB, 12, 12, 16)

    enum class ImageFormat : uint32_t
    {
#define HYP_IMAGE_FORMAT_NAME(name, blockWidth, blockHeight, blockBytes) name,
        HYP_IMAGE_FORMATS(HYP_IMAGE_FORMAT_NAME)
#undef HYP_IMAGE_FORMAT_NAME
    };

    struct ImageFormatDesc
    {
        uint32_t blockWidth;
        uint32_t blockHeight;
        uint32_t blockBytes;
    };

    inline constexpr ImageFormatDesc kImageFormatDescs[] = {
#define HYP_IMAGE_FORMAT_DESC(name, blockWidth, blockHeight, blockBytes) { blockWidth, blockHeight, blockBytes },
        HYP_IMAGE_FORMATS(HYP_IMAGE_FORMAT_DESC)
#undef HYP_IMAGE_FORMAT_DESC
    };

#undef HYP_IMAGE_FORMATS

    inline constexpr uint32_t kImageFormatCount = sizeof(kImageFormatDescs) / sizeof(kImageFormatDescs[0]);

    struct ImageInfo
    {
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t depth = 1;
        uint32_t mipCount = 1;
        uint32_t layerCount = 1;
        uint32_t faceCount = 1;
        ImageFormat format = ImageFormat::RGBA8_UNORM;
    };

    inline constexpr uint32_t kMaxImageMipCount = 32;

    // 返回 0 表示 info 不合法
    inline uint64_t getImageByteSize(const ImageInfo& info) noexcept
    {
        const uint32_t formatIndex = static_cast<uint32_t>(info.format);
        if (formatIndex >= kImageFormatCount || info.width == 0 || info.height == 0 || info.depth == 0
            || info.mipCount == 0 || info.mipCount > kMaxImageMipCount || info.layerCount == 0 || info.faceCount == 0)
            return 0;

        const ImageFormatDesc& desc = kImageFormatDescs[formatIndex];
        uint64_t total = 0;
        for (uint32_t mip = 0; mip < info.mipCount; ++mip)
        {
            const uint64_t width = (info.width >> mip) > 0 ? (info.width >> mip) : 1;
            const uint64_t height = (info.height >> mip) > 0 ? (info.height >> mip) : 1;
            const uint64_t depth = (info.depth >> mip) > 0 ? (info.depth >> mip) : 1;
            const uint64_t blocksX = (width + desc.blockWidth - 1) / desc.blockWidth;
            const uint64_t blocksY = (height + desc.blockHeight - 1) / desc.blockHeight;
            total += blocksX * blocksY * depth * desc.blockBytes;
        }
        return total * info.layerCount * info.faceCount;
    }

    // probe 和 decode 会被多个工作线程并发调用
    class IImageDecoder
    {
    public:
        // 只读取文件头来判断能否解码并填充 ImageInfo, 不解压像素数据
        virtual bool probe(const uint8_t* data, size_t size, ImageInfo* outInfo) = 0;

        // 输出按 mip 从大到小排列, 每个 mip 内按层再按面, 各自紧密排列, 第一行在上
        virtual bool decode(const uint8_t* data, size_t size, const ImageInfo& info, uint8_t* outPixels, size_t outCapacity) = 0;

        virtual void release() = 0;

    protected:
        // 对象由插件创建, 宿主只能通过 release() 销毁它
        ~IImageDecoder() = default;
    };
}
