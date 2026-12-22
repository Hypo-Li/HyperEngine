#include "DerivedDataCache.h"

#include "Compressor.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <random>

namespace hyp
{
    namespace
    {
        constexpr uint32_t kMagic = 0x00434444; // "DDC\\0" in little-endian byte order.
        constexpr uint16_t kFormatVersion = 1;
        constexpr uint8_t kFlagCompressed = 1 << 0;
        constexpr size_t kCompressionThreshold = 64 * 1024;
        constexpr size_t kMinimumSavingsPercent = 5;

        enum class Codec : uint8_t
        {
            None,
            Zstd,
        };

        struct Header
        {
            uint32_t magic;
            uint16_t version;
            uint8_t flags;
            Codec codec;
            uint64_t storedSize;
            uint64_t uncompressedSize;
        };

        static_assert(sizeof(Header) == 24);

        bool isHeaderValid(const Header& header, size_t fileSize)
        {
            if (header.magic != kMagic || header.version != kFormatVersion)
                return false;
            if ((header.flags & ~kFlagCompressed) != 0)
                return false;
            if (header.storedSize > std::numeric_limits<size_t>::max() ||
                header.uncompressedSize > std::numeric_limits<size_t>::max())
            {
                return false;
            }
            if (header.storedSize != fileSize - sizeof(Header))
                return false;

            const bool compressed = (header.flags & kFlagCompressed) != 0;
            return compressed ? header.codec == Codec::Zstd :
                header.codec == Codec::None && header.uncompressedSize == header.storedSize;
        }
    }

    DerivedDataCache::DerivedDataCache(std::filesystem::path cacheRoot, std::string category, bool enableCompression) :
        mCacheRoot(std::move(cacheRoot)),
        mCategory(std::move(category)),
        mEnableCompression(enableCompression)
    {
    }

    std::filesystem::path DerivedDataCache::getCacheFilePath(uint128_t key) const
    {
        char hex[33];
        std::snprintf(hex, sizeof(hex), "%016llx%016llx",
            static_cast<unsigned long long>(key.high), static_cast<unsigned long long>(key.low));
        std::filesystem::path dir = mCacheRoot / mCategory / std::string(hex, hex + 2);
        return dir / (std::string(hex) + ".ddc");
    }

    std::optional<std::vector<uint8_t>> DerivedDataCache::tryLoad(uint128_t key) const
    {
        std::ifstream file(getCacheFilePath(key), std::ios::binary);
        if (!file)
            return std::nullopt;

        file.seekg(0, std::ios::end);
        size_t size = static_cast<size_t>(file.tellg());
        file.seekg(0, std::ios::beg);

        if (size < sizeof(Header))
            return std::nullopt;

        std::vector<uint8_t> fileData(size);
        file.read(reinterpret_cast<char*>(fileData.data()), size);
        if (!file)
            return std::nullopt;

        Header header;
        std::memcpy(&header, fileData.data(), sizeof(header));
        if (!isHeaderValid(header, fileData.size()))
            return std::nullopt;

        std::span<const uint8_t> payload(fileData.data() + sizeof(Header), static_cast<size_t>(header.storedSize));
        if (header.codec == Codec::None)
            return std::vector<uint8_t>(payload.begin(), payload.end());

        std::vector<uint8_t> data(static_cast<size_t>(header.uncompressedSize));
        if (Compressor::decompress(payload, data) != data.size())
            return std::nullopt;
        return data;
    }

    std::optional<DerivedDataPayloadLocation> DerivedDataCache::tryLocate(uint128_t key) const
    {
        std::filesystem::path path = getCacheFilePath(key);
        std::ifstream file(path, std::ios::binary);
        if (!file)
            return std::nullopt;

        file.seekg(0, std::ios::end);
        const size_t size = static_cast<size_t>(file.tellg());
        file.seekg(0, std::ios::beg);
        if (size < sizeof(Header))
            return std::nullopt;

        Header header;
        file.read(reinterpret_cast<char*>(&header), sizeof(header));
        if (!file || !isHeaderValid(header, size) || header.codec != Codec::None)
            return std::nullopt;

        return DerivedDataPayloadLocation{ std::move(path), sizeof(Header), header.storedSize };
    }

    void DerivedDataCache::save(uint128_t key, std::span<const uint8_t> data) const
    {
        std::filesystem::path path = getCacheFilePath(key);
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec)
            return;

        static const uint64_t sTempBase = (static_cast<uint64_t>(std::random_device{}()) << 32) | std::random_device{}();
        static std::atomic<uint64_t> sTempCounter{ 0 };
        std::filesystem::path tempPath = path;
        tempPath += ".tmp" + std::to_string(sTempBase + sTempCounter.fetch_add(1));

        std::span<const uint8_t> payload = data;
        std::vector<uint8_t> compressed;
        Codec codec = Codec::None;

        if (mEnableCompression && data.size() >= kCompressionThreshold)
        {
            compressed = Compressor::compress(data);
            if (compressed.size() * 100 <= data.size() * (100 - kMinimumSavingsPercent))
            {
                payload = compressed;
                codec = Codec::Zstd;
            }
        }

        Header header{
            kMagic,
            kFormatVersion,
            static_cast<uint8_t>(codec == Codec::Zstd ? kFlagCompressed : 0),
            codec,
            payload.size(),
            data.size(),
        };
        std::vector<uint8_t> fileData(sizeof(Header) + payload.size());
        std::memcpy(fileData.data(), &header, sizeof(header));
        std::memcpy(fileData.data() + sizeof(header), payload.data(), payload.size());

        {
            std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
            if (!file)
                return;

            file.write(reinterpret_cast<const char*>(fileData.data()), fileData.size());
            file.flush();
            if (!file)
            {
                file.close();
                std::filesystem::remove(tempPath, ec);
                return;
            }
        }

        std::filesystem::rename(tempPath, path, ec);
        if (ec)
            std::filesystem::remove(tempPath, ec);
    }
}
