#pragma once
#include "GlobeTile.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hyp
{
    // 瓦片地址模板, 比如 "https://host/tiles/{z}/{x}/{y}.png" 或 "D:/Data/{z}/{x}/{-y}.tif"。
    // 解析时把模板拆成"原样文字"和"占位符"交替的片段, 展开时把占位符换成瓦片坐标。
    class GlobeTileAddressTemplate
    {
    public:
        enum class Placeholder : uint8_t
        {
            // {z}: 级别
            Level,
            // {x}: 列
            X,
            // {y}: 从北往南数的行号
            Y,
            // {-y}: 从南往北数的行号(TMS 风格)
            FlippedY,
        };

        static std::optional<GlobeTileAddressTemplate> parse(std::string_view text, std::string* error = nullptr);

        std::string expand(const GlobeTileCoord& key) const;

        const std::string& getSource() const noexcept
        {
            return mSource;
        }

    private:
        struct Segment
        {
            std::string literal;
            std::optional<Placeholder> placeholder;
        };

        GlobeTileAddressTemplate() = default;

        std::string mSource;
        std::vector<Segment> mSegments;
    };
}
