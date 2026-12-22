#include "TextureThumbnailGenerator.h"

#include <Core/Asset/Asset.h>
#include <Core/Common/Compressor.h>
#include <Core/Math/Math.h>
#include <Engine/Texture/Texture2D.h>
#include <Engine/Texture/TextureCube.h>
#include <TextureUtility/Mipmap.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

namespace hyp::ed
{
    namespace
    {
        constexpr uint32_t kCubeThumbnailWidth = 128;
        constexpr uint32_t kCubeThumbnailHeight = 64;

        struct SourcePixels
        {
            Texture::Description description;
            bool isSRGB = false;
            bool isCube = false;
            BulkData compressedPixels;
            std::vector<uint8_t> pixels;
        };

        // 缩略图是给人看的展示图, 不是给 shader 采样的数据贴图——不管源纹理自己是不是 sRGB
        // (法线贴图/粗糙度这类"数据贴图"通常不是), 输出恒定按 sRGB 曲线编码, 因为
        // uploadThumbnail() 建 GPU 纹理时也恒定按 isSRGB=true 处理。源纹理的 isSRGB 只影响
        // 上面解码那一步(必须按真实编码方式解读原始字节, 重采样才能在正确的线性空间做)。
        template <typename DecodedType>
        void encodeLinearToRGBA8(const DecodedType& v, uint8_t* out)
        {
            auto encodeColorChannel = [](float c) -> uint8_t
            {
                return ColorSpace::linearToSrgb(c);
            };
            auto encodeLinearChannel = [](float c) -> uint8_t
            {
                return static_cast<uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f);
            };

            if constexpr (std::is_same_v<DecodedType, float>)
            {
                uint8_t gray = encodeColorChannel(v);
                out[0] = gray; out[1] = gray; out[2] = gray; out[3] = 255;
            }
            else if constexpr (std::is_same_v<DecodedType, float2>)
            {
                out[0] = encodeColorChannel(v.x); out[1] = encodeColorChannel(v.y); out[2] = 0; out[3] = 255;
            }
            else if constexpr (std::is_same_v<DecodedType, float3>)
            {
                out[0] = encodeColorChannel(v.x); out[1] = encodeColorChannel(v.y); out[2] = encodeColorChannel(v.z); out[3] = 255;
            }
            else
            {
                out[0] = encodeColorChannel(v.x); out[1] = encodeColorChannel(v.y); out[2] = encodeColorChannel(v.z);
                out[3] = encodeLinearChannel(v.w);
            }
        }

        // 复用 ITextureUtility 生成 mip 链时用的同一套 resampleImage2D(线性空间滤波、sRGB
        // 感知), 只是目标尺寸是任意值(等比缩放到最长边 kMaxThumbnailEdge), 不是逐级减半
        template <PixelFormat F, bool IsSRGB>
        void resizeToRGBA8Impl(std::span<const uint8_t> srcBytes, uint32_t srcWidth, uint32_t srcHeight, uint32_t dstWidth, uint32_t dstHeight, std::vector<uint8_t>& outRgba8)
        {
            using Traits = PixelFormatTraits<F, IsSRGB>;
            using T = typename Traits::Type;
            auto decode = Traits::getDecode();
            using DecodedType = decltype(decode(std::declval<T>()));

            std::span<const T> typedSrc(reinterpret_cast<const T*>(srcBytes.data()), srcBytes.size() / sizeof(T));

            std::vector<DecodedType> decoded(typedSrc.size());
            for (size_t i = 0; i < typedSrc.size(); ++i)
                decoded[i] = decode(typedSrc[i]);

            std::vector<DecodedType> resized(static_cast<size_t>(dstWidth) * dstHeight);
            resampleImage2D<DecodedType>(
                std::span<const DecodedType>(decoded.data(), decoded.size()), srcWidth, srcHeight,
                std::span<DecodedType>(resized.data(), resized.size()), dstWidth, dstHeight,
                MipmapFilter::Box
            );

            outRgba8.resize(static_cast<size_t>(dstWidth) * dstHeight * 4);
            for (size_t i = 0; i < resized.size(); ++i)
                encodeLinearToRGBA8(resized[i], outRgba8.data() + i * 4);
        }

        // 只支持 8-bit UNORM 格式——16-bit/float(HDR)源需要额外的色调映射决策, 暂不支持,
        // 调用方回退默认占位图
        bool resizeSourcePixelsToRGBA8(PixelFormat format, bool isSRGB, std::span<const uint8_t> src, uint32_t srcWidth, uint32_t srcHeight, uint32_t dstWidth, uint32_t dstHeight, std::vector<uint8_t>& outRgba8)
        {
            switch (format)
            {
            case PixelFormat::R8_UNORM:
                isSRGB ? resizeToRGBA8Impl<PixelFormat::R8_UNORM, true>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8)
                       : resizeToRGBA8Impl<PixelFormat::R8_UNORM, false>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RG8_UNORM:
                isSRGB ? resizeToRGBA8Impl<PixelFormat::RG8_UNORM, true>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8)
                       : resizeToRGBA8Impl<PixelFormat::RG8_UNORM, false>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGB8_UNORM:
                isSRGB ? resizeToRGBA8Impl<PixelFormat::RGB8_UNORM, true>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8)
                       : resizeToRGBA8Impl<PixelFormat::RGB8_UNORM, false>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGBA8_UNORM:
                isSRGB ? resizeToRGBA8Impl<PixelFormat::RGBA8_UNORM, true>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8)
                       : resizeToRGBA8Impl<PixelFormat::RGBA8_UNORM, false>(src, srcWidth, srcHeight, dstWidth, dstHeight, outRgba8);
                return true;
            default:
                return false;
            }
        }

        // dirToEquirectUV()(TextureCube.cpp)的精确代数逆——phi/theta 的标准球坐标定义,
        // 代入验证过 dirToEquirectUV(equirectUVToDirection(u,v)) == (u,v)。用来把等距柱状图
        // 目标像素的 uv 转回方向, 再交给 cubeGetAddressFor() 找立方体上对应的面+uv。
        float3 equirectUVToDirection(float u, float v)
        {
            float phi = u * 2.0f * Math::PI - Math::PI;
            float theta = v * Math::PI;
            float sinTheta = std::sin(theta);
            return float3(sinTheta * std::cos(phi), sinTheta * std::sin(phi), std::cos(theta));
        }

        template <PixelFormat F, bool IsSRGB>
        void resizeCubeToEquirectRGBA8(std::span<const uint8_t> srcBytes, uint32_t faceEdge, uint32_t dstWidth, uint32_t dstHeight, std::vector<uint8_t>& outRgba8)
        {
            using Traits = PixelFormatTraits<F, IsSRGB>;
            using T = typename Traits::Type;
            auto decode = Traits::getDecode();
            using DecodedType = decltype(decode(std::declval<T>()));

            std::span<const T> typedSrc(reinterpret_cast<const T*>(srcBytes.data()), srcBytes.size() / sizeof(T));

            std::vector<DecodedType> decoded(typedSrc.size());
            for (size_t i = 0; i < typedSrc.size(); ++i)
                decoded[i] = decode(typedSrc[i]);

            size_t faceSize = static_cast<size_t>(faceEdge) * faceEdge;
            std::array<std::span<const DecodedType>, 6> faceSpans;
            for (size_t face = 0; face < 6; ++face)
                faceSpans[face] = std::span<const DecodedType>(decoded.data() + face * faceSize, faceSize);

            outRgba8.resize(static_cast<size_t>(dstWidth) * dstHeight * 4);
            for (uint32_t y = 0; y < dstHeight; ++y)
            {
                for (uint32_t x = 0; x < dstWidth; ++x)
                {
                    float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(dstWidth);
                    float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(dstHeight);
                    float3 dir = equirectUVToDirection(u, v);
                    DecodedType sample = sampleCubemap<DecodedType>(faceSpans, faceEdge, dir);
                    // float 格式(HDR 数据)解码结果可能超过 1.0——encodeLinearToRGBA8() 内部的
                    // ColorSpace::linearToSrgb() 会先 clamp 到 [0,1] 再编码, 超出部分直接裁到
                    // 纯白, 缩略图不需要额外做 tonemap。
                    encodeLinearToRGBA8(sample, outRgba8.data() + (static_cast<size_t>(y) * dstWidth + x) * 4);
                }
            }
        }

        // TextureCube 是否是 HDR 数据完全由 PixelFormat 决定, 不是所有 TextureCube 都是——
        // 这里同时支持 8-bit UNORM 和 float 格式(这个项目里 TextureCubeImportDialog.cpp
        // 目前用的是 RGB16_SFLOAT)。float 格式在 PixelFormatTraits 里只有 isSRGB=false
        // 这一个特化, 不需要(也不能)按 isSRGB 分支。
        bool resizeCubeSourcePixelsToEquirectRGBA8(PixelFormat format, bool isSRGB, std::span<const uint8_t> src, uint32_t faceEdge, uint32_t dstWidth, uint32_t dstHeight, std::vector<uint8_t>& outRgba8)
        {
            switch (format)
            {
            case PixelFormat::R8_UNORM:
                isSRGB ? resizeCubeToEquirectRGBA8<PixelFormat::R8_UNORM, true>(src, faceEdge, dstWidth, dstHeight, outRgba8)
                       : resizeCubeToEquirectRGBA8<PixelFormat::R8_UNORM, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RG8_UNORM:
                isSRGB ? resizeCubeToEquirectRGBA8<PixelFormat::RG8_UNORM, true>(src, faceEdge, dstWidth, dstHeight, outRgba8)
                       : resizeCubeToEquirectRGBA8<PixelFormat::RG8_UNORM, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGB8_UNORM:
                isSRGB ? resizeCubeToEquirectRGBA8<PixelFormat::RGB8_UNORM, true>(src, faceEdge, dstWidth, dstHeight, outRgba8)
                       : resizeCubeToEquirectRGBA8<PixelFormat::RGB8_UNORM, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGBA8_UNORM:
                isSRGB ? resizeCubeToEquirectRGBA8<PixelFormat::RGBA8_UNORM, true>(src, faceEdge, dstWidth, dstHeight, outRgba8)
                       : resizeCubeToEquirectRGBA8<PixelFormat::RGBA8_UNORM, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::R16_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::R16_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RG16_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::RG16_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGB16_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::RGB16_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGBA16_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::RGBA16_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::R32_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::R32_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RG32_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::RG32_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGB32_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::RGB32_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            case PixelFormat::RGBA32_SFLOAT:
                resizeCubeToEquirectRGBA8<PixelFormat::RGBA32_SFLOAT, false>(src, faceEdge, dstWidth, dstHeight, outRgba8);
                return true;
            default:
                return false;
            }
        }

        // 要求 srcWidth/srcHeight 不超过 canvasEdge, 否则 offsetX/offsetY 的减法会 uint32_t 下溢。
        void padToSquareRGBA8(std::span<const uint8_t> src, uint32_t srcWidth, uint32_t srcHeight, uint32_t canvasEdge, std::vector<uint8_t>& outRgba8)
        {
            outRgba8.assign(static_cast<size_t>(canvasEdge) * canvasEdge * 4, 0);
            uint32_t offsetX = (canvasEdge - srcWidth) / 2;
            uint32_t offsetY = (canvasEdge - srcHeight) / 2;
            for (uint32_t y = 0; y < srcHeight; ++y)
            {
                const uint8_t* srcRow = src.data() + static_cast<size_t>(y) * srcWidth * 4;
                uint8_t* dstRow = outRgba8.data() + (static_cast<size_t>(y + offsetY) * canvasEdge + offsetX) * 4;
                std::memcpy(dstRow, srcRow, static_cast<size_t>(srcWidth) * 4);
            }
        }

    bool captureSourcePixels(Asset& asset, bool isCube, SourcePixels& out)
    {
        bool wasLoaded = asset.getState() != AssetState::Unloaded;
        if (!wasLoaded)
            asset.load();
        bool captured = false;
        if (isCube)
        {
            if (TextureCube* texture = asset.getRootObject<TextureCube>())
            {
                out.description = texture->getDescription();
                out.isSRGB = texture->isSRGB();
                out.isCube = true;
                if (out.description.width > 0)
                    out.compressedPixels = texture->getSourcePixels();
                captured = out.compressedPixels.getSize() != 0;
            }
        }
        else
        {
            if (Texture2D* texture = asset.getRootObject<Texture2D>())
            {
                out.description = texture->getDescription();
                out.isSRGB = texture->isSRGB();
                out.isCube = false;
                if (out.description.width > 0 && out.description.height > 0)
                    out.compressedPixels = texture->getSourcePixels();
                captured = out.compressedPixels.getSize() != 0;
            }
        }
        if (captured && !out.compressedPixels.isLoaded())
            out.compressedPixels.load();
        if (!wasLoaded)
            asset.tryUnload();
        return captured;
    }

    bool generateTextureThumbnail(const SourcePixels& source, std::vector<uint8_t>& outRgba8)
    {
        const auto& desc = source.description;
        uint32_t fitWidth, fitHeight;
        if (desc.width >= desc.height)
        {
            fitWidth = kThumbnailSize;
            fitHeight = std::max(1u, static_cast<uint32_t>(std::lround(static_cast<double>(desc.height) * kThumbnailSize / desc.width)));
        }
        else
        {
            fitHeight = kThumbnailSize;
            fitWidth = std::max(1u, static_cast<uint32_t>(std::lround(static_cast<double>(desc.width) * kThumbnailSize / desc.height)));
        }
        std::vector<uint8_t> fitPixels;
        if (!resizeSourcePixelsToRGBA8(desc.format, source.isSRGB, source.pixels, desc.width, desc.height, fitWidth, fitHeight, fitPixels))
            return false;
        padToSquareRGBA8(fitPixels, fitWidth, fitHeight, kThumbnailSize, outRgba8);
        return true;
    }

    bool generateCubeThumbnail(const SourcePixels& source, std::vector<uint8_t>& outRgba8)
    {
        std::vector<uint8_t> equirectPixels;
        if (!resizeCubeSourcePixelsToEquirectRGBA8(source.description.format, source.isSRGB, source.pixels,
            source.description.width, kCubeThumbnailWidth, kCubeThumbnailHeight, equirectPixels))
            return false;
        padToSquareRGBA8(equirectPixels, kCubeThumbnailWidth, kCubeThumbnailHeight, kThumbnailSize, outRgba8);
        return true;
    }

    }

    bool TextureThumbnailGenerator::supports(const Class& assetClass) const noexcept
    {
        return assetClass.isDerivedFrom(Texture2D::staticClass()) ||
               assetClass.isDerivedFrom(TextureCube::staticClass());
    }

    IThumbnailGenerator::Preparation TextureThumbnailGenerator::prepare(Asset& asset) const
    {
        Class* rootClass = asset.getRootClass();
        if (!rootClass || !supports(*rootClass))
            return {};
        bool isCube = rootClass->isDerivedFrom(TextureCube::staticClass());
        auto source = std::make_shared<SourcePixels>();
        if (!captureSourcePixels(asset, isCube, *source))
            return {};
        return Work([source]() -> std::optional<Pixels>
        {
            source->pixels = Compressor::decompress(source->compressedPixels.getData());
            Pixels pixels;
            bool generated = source->isCube ? generateCubeThumbnail(*source, pixels)
                                            : generateTextureThumbnail(*source, pixels);
            if (!generated)
                return std::nullopt;
            return pixels;
        });
    }
}
