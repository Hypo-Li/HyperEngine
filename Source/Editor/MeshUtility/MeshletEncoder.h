#pragma once
#include "MeshletBuilder.h"

#include <cstdint>
#include <limits>
#include <vector>

namespace hyp::ed
{
    constexpr int32_t kAutoPositionPrecision = std::numeric_limits<int32_t>::min();

    struct MeshletEncodeSettings
    {
        int32_t positionPrecision = kAutoPositionPrecision;
        int32_t normalPrecision = -1;
        int32_t tangentPrecision = -1;
    };

    struct MeshletSectionSizes
    {
        uint32_t materialTable = 0;
        uint32_t vertReuseBatchInfo = 0;
        uint32_t decodeInfo = 0;
        uint32_t index = 0;
        uint32_t position = 0;
        uint32_t attribute = 0;
    };

    struct MeshletTexCoordInfo
    {
        uint32_t min[2]{};
        uint32_t bits[2]{};
    };

    struct MeshletEncodingInfo
    {
        uint32_t bitsPerIndex = 0;
        uint32_t bitsPerAttribute = 0;
        uint32_t normalPrecision = 0;
        uint32_t tangentPrecision = 0;
        uint32_t colorMode = vg::kVertexColorModeConstant;
        int32_t colorMin[4]{ 255, 255, 255, 255 };
        uint32_t colorBits[4]{};
        MeshletTexCoordInfo texCoords[vg::kMaxTexCoordCount];
        int32_t positionPrecision = 0;
        int3 positionStart{ 0 };
        uint3 positionBits{ 0 };
        std::vector<uint32_t> quantizedPositions;
        float3 boundsMin{ 0.0f };
        float3 boundsMax{ 0.0f };
        float edgeLength = 0.0f;
        std::vector<std::vector<uint8_t>> batchTriangleCounts;
        MeshletSectionSizes sizes;
    };

    struct MeshletEncodeResult
    {
        int32_t positionPrecision = 0;
        int32_t normalPrecision = 0;
        int32_t tangentPrecision = 0;
        bool hasTangents = false;
        uint32_t texCoordCount = 0;
        std::vector<MeshletEncodingInfo> meshlets;
    };

    uint32_t encodeTexCoordFloat(float value, uint32_t mantissaBits);

    MeshletEncodeResult encodeMeshlets(MeshletDAG& dag, const MeshletEncodeSettings& settings);
}
