#pragma once
#include "MeshletEncoder.h"

#include <Engine/Mesh/VirtualGeometryMetadata.h>

#include <cstdint>
#include <vector>

namespace hyp::ed
{
    struct PageBuildSettings
    {
        uint32_t targetResidencyKb = 32;
    };

    bool buildVirtualGeometryPages(
        const MeshletDAG& dag, const MeshletEncodeResult& encoded, const PageBuildSettings& settings, vg::PagedGeometry& outPages);
}
