#pragma once
#include <Renderer/VirtualGeometry/VirtualGeometryFormat.h>

#include <cstdint>
#include <span>
#include <vector>

namespace hyp::vg
{
    std::vector<uint8_t> packMetadata(const PagedGeometry& geometry);

    bool unpackMetadata(std::span<const uint8_t> bytes, PagedGeometry& outGeometry);
}
