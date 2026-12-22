#pragma once
#include <Core/Common/Hash.h>
#include <Core/Math/Vector.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace hyp::vg
{
    constexpr uint32_t kMaxMeshletTriangles = 128;
    constexpr uint32_t kMaxMeshletVertices = 256;
    constexpr uint32_t kMaxMeshletMaterials = 64;
    constexpr uint32_t kMaxTexCoordCount = 4;
    constexpr uint32_t kIndexOffsetBits = 5;

    constexpr uint32_t kRootPageSize = 1u << 15;
    constexpr uint32_t kStreamingPageSize = 1u << 17;
    constexpr uint32_t kMaxMeshletsPerRootPage = 64;
    constexpr uint32_t kMaxMeshletsPerStreamingPage = 256;
    constexpr uint32_t kMeshletsPerPageBits = 8;
    constexpr uint32_t kMaxMeshletsPerGroup = 511;
    constexpr uint32_t kMaxPagesPerGroup = 31;
    constexpr uint32_t kMaxPages = 1u << 16;
    constexpr uint32_t kMaxHierarchyNodes = 1u << 16;
    constexpr uint32_t kPageHeaderSize = 16;

    constexpr uint32_t kHierarchyFanout = 4;

    constexpr int32_t kMinPositionPrecision = -20;
    constexpr int32_t kMaxPositionPrecision = 43;
    constexpr uint32_t kMaxPositionBits = 23;
    constexpr uint32_t kMaxNormalPrecision = 15;
    constexpr uint32_t kMaxTangentPrecision = 12;
    constexpr uint32_t kTexCoordExponentBits = 5;
    constexpr uint32_t kTexCoordMantissaBits = 14;
    constexpr uint32_t kMaxTexCoordBits = 1 + kTexCoordExponentBits + kTexCoordMantissaBits;

    constexpr uint32_t kMeshletFlagRootLeaf = 0x1;
    constexpr uint32_t kMeshletFlagStreamingLeaf = 0x2;
    constexpr uint32_t kMeshletFlagFullLeaf = 0x4;
    constexpr uint32_t kMeshletFlagRootGroup = 0x8;

    constexpr uint32_t kFixupMagic = 0x50464756u;
    constexpr uint32_t kFixupFlagInstalled = 1;

    constexpr uint32_t kInvalidChildReference = 0xFFFFFFFFu;
    constexpr uint32_t kInteriorSlotPageRangeKey = 0xFFFFFFFFu;
    constexpr uint32_t kNegativeMinLodErrorBit = 0x80000000u;
    constexpr uint32_t kNoAssemblyTransform = 0xFFFFu;

    constexpr uint32_t kVertexColorModeConstant = 0;
    constexpr uint32_t kVertexColorModeVariable = 1;

    inline uint32_t getPackedBits(uint32_t value, uint32_t bitCount, uint32_t bitOffset) noexcept
    {
        return (value >> bitOffset) & ((1u << bitCount) - 1u);
    }

    inline void setPackedBits(uint32_t& value, uint32_t bits, uint32_t bitCount, uint32_t bitOffset) noexcept
    {
        const uint32_t mask = ((1u << bitCount) - 1u) << bitOffset;
        assert(bits <= (mask >> bitOffset));
        value = (value & ~mask) | (bits << bitOffset);
    }

    struct MeshletHeader
    {
        uint32_t vertexCountAndPositionOffset;
        uint32_t triangleCountAndIndexOffset;
        uint32_t colorMin;
        uint32_t colorBitsAndGroupIndex;

        int3 posStart;
        uint32_t precisionBits;

        float4 lodBounds;

        float3 boxBoundsCenter;
        uint32_t lodErrorAndEdgeLength;

        float3 boxBoundsExtent;
        uint32_t flagsAndBoneInfluences;

        uint32_t attributeOffsetAndBits;
        uint32_t decodeInfo;
        uint32_t texCoordBitOffsets;
        uint32_t materialInfo;

        uint32_t normalCone;
        uint32_t reserved0;
        uint32_t reserved1;
        uint32_t parentLodErrorAndRadius;

        uint32_t vertReuseBatchInfo[4];

        uint32_t getVertexCount() const noexcept { return getPackedBits(vertexCountAndPositionOffset, 14, 0); }
        uint32_t getPositionOffset() const noexcept { return getPackedBits(vertexCountAndPositionOffset, 18, 14); }
        void setVertexCount(uint32_t value) noexcept { setPackedBits(vertexCountAndPositionOffset, value, 14, 0); }
        void setPositionOffset(uint32_t value) noexcept { setPackedBits(vertexCountAndPositionOffset, value, 18, 14); }

        uint32_t getTriangleCount() const noexcept { return getPackedBits(triangleCountAndIndexOffset, 8, 0); }
        uint32_t getIndexOffset() const noexcept { return getPackedBits(triangleCountAndIndexOffset, 24, 8); }
        void setTriangleCount(uint32_t value) noexcept { setPackedBits(triangleCountAndIndexOffset, value, 8, 0); }
        void setIndexOffset(uint32_t value) noexcept { setPackedBits(triangleCountAndIndexOffset, value, 24, 8); }

        uint32_t getColorBits(uint32_t channel) const noexcept { return getPackedBits(colorBitsAndGroupIndex, 4, channel * 4); }
        void setColorBits(uint32_t channel, uint32_t value) noexcept { setPackedBits(colorBitsAndGroupIndex, value, 4, channel * 4); }
        uint32_t getGroupIndex() const noexcept { return getPackedBits(colorBitsAndGroupIndex, 16, 16); }
        void setGroupIndex(uint32_t value) noexcept { setPackedBits(colorBitsAndGroupIndex, value & 0xFFFFu, 16, 16); }

        uint32_t getColorMin(uint32_t channel) const noexcept { return getPackedBits(colorMin, 8, channel * 8); }
        void setColorMin(uint32_t channel, uint32_t value) noexcept { setPackedBits(colorMin, value, 8, channel * 8); }

        uint32_t getBitsPerIndex() const noexcept { return getPackedBits(precisionBits, 3, 0) + 1; }
        int32_t getPositionPrecision() const noexcept { return static_cast<int32_t>(getPackedBits(precisionBits, 6, 3)) + kMinPositionPrecision; }
        uint32_t getPositionBits(uint32_t axis) const noexcept { return getPackedBits(precisionBits, 5, 9 + axis * 5); }
        uint32_t getNormalPrecision() const noexcept { return getPackedBits(precisionBits, 4, 24); }
        uint32_t getTangentPrecision() const noexcept { return getPackedBits(precisionBits, 4, 28); }
        void setBitsPerIndex(uint32_t value) noexcept { setPackedBits(precisionBits, value - 1, 3, 0); }
        void setPositionPrecision(int32_t value) noexcept { setPackedBits(precisionBits, static_cast<uint32_t>(value - kMinPositionPrecision), 6, 3); }
        void setPositionBits(uint32_t axis, uint32_t value) noexcept { setPackedBits(precisionBits, value, 5, 9 + axis * 5); }
        void setNormalPrecision(uint32_t value) noexcept { setPackedBits(precisionBits, value, 4, 24); }
        void setTangentPrecision(uint32_t value) noexcept { setPackedBits(precisionBits, value, 4, 28); }

        uint32_t getLodErrorHalf() const noexcept { return lodErrorAndEdgeLength & 0xFFFFu; }
        uint32_t getEdgeLengthHalf() const noexcept { return lodErrorAndEdgeLength >> 16; }
        void setLodErrorHalf(uint32_t half) noexcept { setPackedBits(lodErrorAndEdgeLength, half, 16, 0); }
        void setEdgeLengthHalf(uint32_t half) noexcept { setPackedBits(lodErrorAndEdgeLength, half, 16, 16); }

        uint32_t getFlags() const noexcept { return getPackedBits(flagsAndBoneInfluences, 4, 0); }
        void setFlags(uint32_t value) noexcept { setPackedBits(flagsAndBoneInfluences, value, 4, 0); }

        uint32_t getAttributeOffset() const noexcept { return getPackedBits(attributeOffsetAndBits, 22, 0); }
        uint32_t getBitsPerAttribute() const noexcept { return getPackedBits(attributeOffsetAndBits, 10, 22); }
        void setAttributeOffset(uint32_t value) noexcept { setPackedBits(attributeOffsetAndBits, value, 22, 0); }
        void setBitsPerAttribute(uint32_t value) noexcept { setPackedBits(attributeOffsetAndBits, value, 10, 22); }

        uint32_t getDecodeInfoOffset() const noexcept { return getPackedBits(decodeInfo, 22, 0); }
        bool getHasTangents() const noexcept { return getPackedBits(decodeInfo, 1, 22) != 0; }
        uint32_t getTexCoordCount() const noexcept { return getPackedBits(decodeInfo, 3, 24); }
        uint32_t getColorMode() const noexcept { return getPackedBits(decodeInfo, 1, 27); }
        void setDecodeInfoOffset(uint32_t value) noexcept { setPackedBits(decodeInfo, value, 22, 0); }
        void setHasTangents(bool value) noexcept { setPackedBits(decodeInfo, value ? 1u : 0u, 1, 22); }
        void setTexCoordCount(uint32_t value) noexcept { setPackedBits(decodeInfo, value, 3, 24); }
        void setColorMode(uint32_t value) noexcept { setPackedBits(decodeInfo, value, 1, 27); }

        uint32_t getTexCoordBitOffset(uint32_t texCoordIndex) const noexcept { return getPackedBits(texCoordBitOffsets, 8, texCoordIndex * 8); }
        void setTexCoordBitOffset(uint32_t texCoordIndex, uint32_t value) noexcept { setPackedBits(texCoordBitOffsets, value, 8, texCoordIndex * 8); }

        uint32_t getParentLodErrorHalf() const noexcept { return parentLodErrorAndRadius & 0xFFFFu; }
        void setParentLodErrorHalf(uint32_t half) noexcept { setPackedBits(parentLodErrorAndRadius, half, 16, 0); }
    };

    static_assert(sizeof(MeshletHeader) == 128);

    struct PageState
    {
        uint32_t bulkOffset;
        uint32_t bulkSize;
        uint32_t pageSize;
        uint32_t firstDependency;
        uint16_t dependencyCount;
        uint8_t maxHierarchyDepth;
        uint8_t flags;
    };

    static_assert(sizeof(PageState) == 20);

    struct HierarchyNode
    {
        struct CenterAndErrors
        {
            float3 boxBoundsCenter;
            uint32_t errors;
        };

        struct ExtentAndChild
        {
            float3 boxBoundsExtent;
            uint32_t childReference;
        };

        struct PageRangeAndPart
        {
            uint32_t pageRangeKey;
            uint32_t meshletCountAndAssembly;
            uint32_t reserved;
        };

        float4 lodBounds[kHierarchyFanout];
        CenterAndErrors centerAndErrors[kHierarchyFanout];
        ExtentAndChild extentAndChild[kHierarchyFanout];
        PageRangeAndPart pageRangeAndPart[kHierarchyFanout];
    };

    static_assert(sizeof(HierarchyNode) == 240);

    struct PageRangeKey
    {
        uint32_t value = 0;

        static PageRangeKey make(uint32_t startPage, uint32_t pageCount, bool hasStreamingPages) noexcept
        {
            assert(pageCount <= kMaxPagesPerGroup);
            assert(startPage < (1u << 25) - 1u);
            PageRangeKey key;
            if (pageCount > 0)
                key.value = pageCount | (startPage << 5) | (hasStreamingPages ? (1u << 30) : 0u);
            return key;
        }

        bool isEmpty() const noexcept { return getPageCount() == 0; }
        uint32_t getPageCount() const noexcept { return value & 0x1Fu; }
        uint32_t getStartPage() const noexcept { return (value >> 5) & ((1u << 25) - 1u); }
        bool hasStreamingPages() const noexcept { return (value & (1u << 30)) != 0; }
    };

    struct FixupChunkHeader
    {
        uint32_t magic;
        uint16_t groupFixupCount;
        uint16_t partFixupCount;
        uint16_t meshletCount;
        uint16_t reconsiderPageCount;
        uint32_t parentFixupCount;
        uint32_t hierarchyLocationCount;
        uint32_t meshletIndexCount;
    };

    struct GroupFixup
    {
        uint32_t pageRangeKey;
        uint32_t flags;
        uint16_t firstPartFixup;
        uint16_t partFixupCount;
        uint16_t firstParentFixup;
        uint16_t parentFixupCount;
    };

    struct PartFixup
    {
        uint16_t pageIndex;
        uint8_t startMeshletIndex;
        uint8_t leafCounter;
        uint32_t firstHierarchyLocation;
        uint32_t hierarchyLocationCount;
    };

    struct ParentFixup
    {
        uint16_t pageIndex;
        uint16_t partFixupPageIndex;
        uint16_t partFixupIndex;
        uint16_t meshletIndexCount;
        uint16_t firstMeshletIndex;
    };

    static_assert(sizeof(FixupChunkHeader) == 24);
    static_assert(sizeof(GroupFixup) == 16);
    static_assert(sizeof(PartFixup) == 12);
    static_assert(sizeof(ParentFixup) == 10);

    constexpr size_t getFixupChunkSize(
        uint32_t groupFixupCount, uint32_t partFixupCount, uint32_t parentFixupCount,
        uint32_t hierarchyLocationCount, uint32_t reconsiderPageCount, uint32_t meshletIndexCount) noexcept
    {
        return sizeof(FixupChunkHeader)
            + groupFixupCount * sizeof(GroupFixup)
            + partFixupCount * sizeof(PartFixup)
            + parentFixupCount * sizeof(ParentFixup)
            + hierarchyLocationCount * sizeof(uint32_t)
            + reconsiderPageCount * sizeof(uint16_t)
            + meshletIndexCount * sizeof(uint8_t);
    }

    struct MetadataHeader
    {
        float3 boundsOrigin;
        float3 boundsExtent;
        float boundsRadius;
        int32_t positionPrecision;
        int32_t normalPrecision;
        int32_t tangentPrecision;
        uint32_t rootPageCount;
        uint32_t pageCount;
        uint32_t meshletCount;
        uint32_t hierarchyNodeCount;
        uint32_t rootNodeIndex;
        uint32_t inputTriangleCount;
        uint32_t inputVertexCount;
        uint128_t dataKey;
        uint64_t dataSize;
    };

    struct PagedGeometry
    {
        MetadataHeader header{};
        std::vector<PageState> pageStates;
        std::vector<uint16_t> pageDependencies;
        std::vector<HierarchyNode> hierarchyNodes;
        std::vector<uint8_t> rootData;
        std::vector<uint8_t> streamingData;
    };

    struct StreamingSource
    {
        std::filesystem::path path;
        uint64_t offset = 0;
        uint64_t size = 0;
    };

    struct MeshSource
    {
        uint128_t key;
        std::shared_ptr<const PagedGeometry> geometry;
        StreamingSource streaming;
    };
}
