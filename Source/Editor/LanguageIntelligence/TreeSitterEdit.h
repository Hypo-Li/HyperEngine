#pragma once

#include <cstdint>

namespace hyp::lang
{
    // Tree-sitter independent representation of TSPoint and TSInputEdit.
    struct SourcePoint
    {
        std::uint32_t row = 0;
        std::uint32_t column = 0;
    };

    struct SourceEdit
    {
        std::uint32_t startByte = 0;
        std::uint32_t oldEndByte = 0;
        std::uint32_t newEndByte = 0;
        SourcePoint startPoint;
        SourcePoint oldEndPoint;
        SourcePoint newEndPoint;
    };
}
