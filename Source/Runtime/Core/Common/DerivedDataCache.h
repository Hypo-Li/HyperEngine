#pragma once
#include <Core/Common/Api.h>
#include "Hash.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hyp
{
    // 按内容哈希寻址的本地缓存文件读写——文件路径 = cacheRoot / category / <key 的前 2 位 hex> /
    // <key 的 32 位 hex>.ddc。每个文件都带版本化头部，记录压缩状态、编解码器和 payload 大小；
    // 调用方仍自行定义 payload 内部组帧格式(比如 ShaderCache 的三段变长 blob)。
    //
    // key 用 128-bit——不引入冲突检测机制, 单纯靠 128-bit 空间把碰撞概率压到物理上可以无视的
    // 量级(调用方必须保证自己拼 key 时全程走 128-bit 的 Hash::compute/combine, 中途混进任何
    // 只有 64-bit 真实熵的值都会把这份保证拉低回 64-bit)。
    //
    // 缓存文件本身可随时删除、可重建, 不做任何失效检测——命中与否只影响要不要重新调用具体的
    // 生成逻辑, 不影响正确性。
    struct DerivedDataPayloadLocation
    {
        std::filesystem::path path;
        uint64_t payloadOffset = 0;
        uint64_t payloadSize = 0;
    };

    class HYP_API DerivedDataCache
    {
    public:
        // Compression is opt-in because DDC also stores tiny or already-compressed payloads.
        // Enabled entries above the internal threshold are compressed only when it saves space.
        DerivedDataCache(std::filesystem::path cacheRoot, std::string category, bool enableCompression = false);

        std::optional<std::vector<uint8_t>> tryLoad(uint128_t key) const;

        // 压缩条目不能按偏移随机读, 返回空
        std::optional<DerivedDataPayloadLocation> tryLocate(uint128_t key) const;

        void save(uint128_t key, std::span<const uint8_t> data) const;

    private:
        std::filesystem::path getCacheFilePath(uint128_t key) const;

        std::filesystem::path mCacheRoot;
        std::string mCategory;
        bool mEnableCompression = false;
    };
}
