#include "MeshletPageBuilder.h"

#include <glm/glm.hpp>

#include <Core/Common/Float16.h>
#include <Core/Common/LogSystem.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <span>

namespace hyp::ed
{
    namespace
    {
        uint32_t packMaterialFastPath(
            uint32_t material0Length, uint32_t material0Index, uint32_t material1Length, uint32_t material1Index, uint32_t material2Index) noexcept
        {
            assert(material0Index < 64 && material1Index < 64 && material2Index < 64);
            assert(material0Length >= 1 && material0Length <= 128);
            assert(material1Length <= 64 && material1Length <= material0Length);
            return material0Index | (material1Index << 6) | (material2Index << 12) | ((material0Length - 1u) << 18) | (material1Length << 25);
        }

        uint32_t packMaterialSlowPath(uint32_t tableOffset, uint32_t rangeCount) noexcept
        {
            assert(tableOffset < (1u << 19));
            assert(rangeCount >= 1 && rangeCount <= vg::kMaxMeshletMaterials);
            return tableOffset | ((rangeCount - 1u) << 19) | 0xFE000000u;
        }

        uint32_t packMaterialTableRange(uint32_t triangleStart, uint32_t triangleCount, uint32_t materialIndex) noexcept
        {
            assert(triangleStart <= 128 && triangleCount <= 128 && materialIndex < 64);
            return triangleStart | (triangleCount << 8) | (materialIndex << 16);
        }

        uint32_t packNodeErrors(uint32_t maxParentLodErrorHalf, uint32_t minLodErrorHalf) noexcept
        {
            return maxParentLodErrorHalf | (minLodErrorHalf << 16);
        }

        uint32_t packNodeMeshletCount(uint32_t meshletCount) noexcept
        {
            assert(meshletCount <= vg::kMaxMeshletsPerGroup);
            return vg::kNoAssemblyTransform | (meshletCount << 16);
        }

        uint32_t packHierarchyLocation(uint32_t nodeIndex, uint32_t slotIndex) noexcept
        {
            assert(slotIndex < vg::kHierarchyFanout && nodeIndex < vg::kMaxHierarchyNodes);
            return slotIndex | (nodeIndex << 2);
        }

        constexpr uint32_t kNone = ~0u;
        constexpr float kPi = 3.14159265358979323846f;
        uint32_t alignUp(uint32_t value, uint32_t alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }

        class BitWriter
        {
        public:
            explicit BitWriter(std::vector<uint8_t>& buffer) : mBuffer(buffer) {}

            void put(uint32_t value, uint32_t bitCount)
            {
                if (bitCount == 0)
                    return;
                assert(bitCount <= 32);
                assert(bitCount == 32 || value < (1u << bitCount));
                mPending |= static_cast<uint64_t>(value) << mPendingBits;
                mPendingBits += bitCount;
                while (mPendingBits >= 8)
                {
                    mBuffer.push_back(static_cast<uint8_t>(mPending));
                    mPending >>= 8;
                    mPendingBits -= 8;
                }
            }

            void flush(uint32_t alignment)
            {
                if (mPendingBits > 0)
                    mBuffer.push_back(static_cast<uint8_t>(mPending));
                mPending = 0;
                mPendingBits = 0;
                while (mBuffer.size() % alignment != 0)
                    mBuffer.push_back(0);
            }

        private:
            std::vector<uint8_t>& mBuffer;
            uint64_t mPending = 0;
            uint32_t mPendingBits = 0;
        };

        void appendBits(std::vector<uint32_t>& words, uint32_t& bitPosition, uint32_t value, uint32_t bitCount)
        {
            const uint32_t word = bitPosition >> 5;
            const uint32_t offset = bitPosition & 31u;
            words[word] |= value << offset;
            if (offset + bitCount > 32)
                words[word + 1] |= value >> (32 - offset);
            bitPosition += bitCount;
        }

        float2 octahedronEncode(float3 n)
        {
            float3 absN = glm::abs(n);
            n /= (absN.x + absN.y + absN.z);
            if (n.z < 0.0f)
            {
                absN = glm::abs(n);
                n.x = (n.x >= 0.0f) ? (1.0f - absN.y) : (absN.y - 1.0f);
                n.y = (n.y >= 0.0f) ? (1.0f - absN.x) : (absN.x - 1.0f);
            }
            return float2(n.x, n.y);
        }

        float3 octahedronDecode(int32_t x, int32_t y, int32_t bits)
        {
            const int32_t maxValue = (1 << bits) - 1;
            float fx = static_cast<float>(x) * (2.0f / static_cast<float>(maxValue)) - 1.0f;
            float fy = static_cast<float>(y) * (2.0f / static_cast<float>(maxValue)) - 1.0f;
            const float fz = 1.0f - std::abs(fx) - std::abs(fy);
            const float t = std::clamp(-fz, 0.0f, 1.0f);
            fx += (fx >= 0.0f ? -t : t);
            fy += (fy >= 0.0f ? -t : t);
            return glm::normalize(float3(fx, fy, fz));
        }

        uint32_t packNormal(const float3& normal, uint32_t bits)
        {
            if (bits == 0)
                return 0;

            const int32_t maxValue = (1 << bits) - 1;
            const float2 coordinate = octahedronEncode(normal);
            const float scale = 0.5f * static_cast<float>(maxValue);
            const int32_t baseX = std::clamp(static_cast<int32_t>(coordinate.x * scale + scale), 0, maxValue);
            const int32_t baseY = std::clamp(static_cast<int32_t>(coordinate.y * scale + scale), 0, maxValue);

            float minError = 1.0f;
            int32_t bestX = 0;
            int32_t bestY = 0;
            for (int32_t offsetY = 0; offsetY < 2; ++offsetY)
            {
                for (int32_t offsetX = 0; offsetX < 2; ++offsetX)
                {
                    const int32_t testX = baseX + offsetX;
                    const int32_t testY = baseY + offsetY;
                    if (testX > maxValue || testY > maxValue)
                        continue;
                    const float error = std::abs(1.0f - glm::dot(octahedronDecode(testX, testY, static_cast<int32_t>(bits)), normal));
                    if (error < minError)
                    {
                        minError = error;
                        bestX = testX;
                        bestY = testY;
                    }
                }
            }
            return (static_cast<uint32_t>(bestY) << bits) | static_cast<uint32_t>(bestX);
        }

        float3 unpackNormal(uint32_t packed, uint32_t bits)
        {
            const uint32_t maxValue = (1u << bits) - 1u;
            float x = static_cast<float>(packed & maxValue) * (2.0f / static_cast<float>(maxValue)) - 1.0f;
            float y = static_cast<float>(packed >> bits) * (2.0f / static_cast<float>(maxValue)) - 1.0f;
            const float z = 1.0f - std::abs(x) - std::abs(y);
            const float t = std::clamp(-z, 0.0f, 1.0f);
            x += (x >= 0.0f) ? -t : t;
            y += (y >= 0.0f) ? -t : t;
            return glm::normalize(float3(x, y, z));
        }

        bool packTangentAngle(uint32_t& angleOut, float3 tangentX, float3 tangentZ, uint32_t bits)
        {
            if (std::abs(tangentZ.z) > std::abs(tangentZ.x))
            {
                std::swap(tangentZ.x, tangentZ.z);
                std::swap(tangentX.x, tangentX.z);
            }

            const float3 referenceXRaw(-tangentZ.y, tangentZ.x, 0.0f);
            const float referenceLength = glm::length(referenceXRaw);
            const float3 referenceX = referenceLength > 1e-8f ? referenceXRaw / referenceLength : float3(0.0f);
            const float3 referenceY = glm::cross(tangentZ, referenceX);

            const float x = glm::dot(tangentX, referenceX);
            const float y = glm::dot(tangentX, referenceY);
            if (x * x + y * y < 0.0001f)
                return false;

            float angle = std::atan2(y, x);
            if (angle < kPi)
                angle += 2.0f * kPi;
            const float unitAngle = angle / (2.0f * kPi);
            const int32_t intAngle = static_cast<int32_t>(std::floor(unitAngle * static_cast<float>(1u << bits) + 0.5f));
            angleOut = static_cast<uint32_t>(intAngle) & ((1u << bits) - 1u);
            return true;
        }

        uint32_t mortonExpand(uint32_t x)
        {
            x &= 0x000003ffu;
            x = (x ^ (x << 16)) & 0xff0000ffu;
            x = (x ^ (x << 8)) & 0x0300f00fu;
            x = (x ^ (x << 4)) & 0x030c30c3u;
            x = (x ^ (x << 2)) & 0x09249249u;
            return x;
        }

        struct SectionTotals
        {
            uint32_t materialTable = 0;
            uint32_t vertReuse = 0;
            uint32_t decodeInfo = 0;
            uint32_t index = 0;
            uint32_t position = 0;
            uint32_t attribute = 0;
        };

        SectionTotals operator+(const SectionTotals& totals, const MeshletSectionSizes& sizes)
        {
            return {
                totals.materialTable + sizes.materialTable, totals.vertReuse + sizes.vertReuseBatchInfo,
                totals.decodeInfo + sizes.decodeInfo, totals.index + sizes.index,
                totals.position + sizes.position, totals.attribute + sizes.attribute
            };
        }

        uint32_t calcPageSize(const SectionTotals& totals, uint32_t meshletCount)
        {
            return vg::kPageHeaderSize + meshletCount * static_cast<uint32_t>(sizeof(vg::MeshletHeader))
                + alignUp(totals.materialTable, 16) + alignUp(totals.vertReuse, 16) + alignUp(totals.decodeInfo, 16)
                + totals.index + totals.position + totals.attribute;
        }

        struct HierarchyRef
        {
            uint32_t node = kNone;
            uint32_t slot = kNone;
        };

        struct Part
        {
            std::vector<uint32_t> meshlets;
            float3 boundsMin{ std::numeric_limits<float>::max() };
            float3 boundsMax{ std::numeric_limits<float>::lowest() };
            float minLodError = std::numeric_limits<float>::max();
            uint32_t pageIndex = kNone;
            uint32_t groupIndex = kNone;
            uint32_t pageMeshletOffset = kNone;
            std::vector<HierarchyRef> hierarchyRefs;
        };

        struct Page
        {
            uint32_t partsStart = 0;
            uint32_t partsCount = 0;
            uint32_t meshletCount = 0;
            SectionTotals totals;
            uint32_t maxHierarchyPartDepth = 0;
            uint32_t maxHierarchyDepth = 0;
            std::vector<uint16_t> dependencies;
        };

        struct ParentFixupData
        {
            uint32_t pageIndex = kNone;
            uint32_t partFixupPageIndex = kNone;
            uint32_t partFixupIndex = kNone;
            std::vector<uint8_t> meshletIndices;
        };

        struct GroupFixupData
        {
            uint32_t groupIndex = kNone;
            uint32_t pageRangeKey = 0;
            uint32_t firstPartFixup = 0;
            uint32_t partFixupCount = 0;
            std::vector<ParentFixupData> parentFixups;
        };

        struct PartFixupData
        {
            uint32_t pageIndex = kNone;
            uint32_t startMeshletIndex = kNone;
            uint32_t leafCounter = 0;
            std::vector<HierarchyRef> hierarchyLocations;
        };

        struct PageFixups
        {
            std::vector<GroupFixupData> groupFixups;
            std::vector<PartFixupData> partFixups;
            std::vector<uint16_t> reconsiderPages;
        };

        struct IntermediateNode
        {
            float3 boundsMin{ 0.0f };
            float3 boundsMax{ 0.0f };
            std::vector<uint32_t> children;
            uint32_t partIndex = kNone;

            bool isLeaf() const noexcept { return partIndex != kNone; }
        };

        struct HierarchyBuildNode
        {
            Spheref lodBounds[vg::kHierarchyFanout];
            float3 boundsMin[vg::kHierarchyFanout]{};
            float3 boundsMax[vg::kHierarchyFanout]{};
            float minLodError[vg::kHierarchyFanout]{};
            float maxParentLodError[vg::kHierarchyFanout]{};
            uint32_t childNode[vg::kHierarchyFanout] = { kNone, kNone, kNone, kNone };
            uint32_t meshletCount[vg::kHierarchyFanout]{};
            uint32_t partIndex[vg::kHierarchyFanout] = { kNone, kNone, kNone, kNone };
        };

        float getBoundsSurfaceArea(const float3& boundsMin, const float3& boundsMax)
        {
            const float x = boundsMax[0] - boundsMin[0];
            const float y = boundsMax[1] - boundsMin[1];
            const float z = boundsMax[2] - boundsMin[2];
            return 0.5f * (x * y + x * z + y * z);
        }

        float bvhCost(const std::vector<IntermediateNode>& nodes, std::span<const uint32_t> indices)
        {
            float3 boundsMin(std::numeric_limits<float>::max());
            float3 boundsMax(std::numeric_limits<float>::lowest());
            for (uint32_t index : indices)
            {
                boundsMin = glm::min(boundsMin, nodes[index].boundsMin);
                boundsMax = glm::max(boundsMax, nodes[index].boundsMax);
            }
            return getBoundsSurfaceArea(boundsMin, boundsMax);
        }

        void bvhSortNodes(const std::vector<IntermediateNode>& nodes, std::span<uint32_t> indices, const std::array<uint32_t, vg::kHierarchyFanout>& childSizes)
        {
            for (uint32_t level = 0; level < 2; ++level)
            {
                const uint32_t bucketCount = 1u << level;
                const uint32_t childrenPerBucket = vg::kHierarchyFanout >> level;
                const uint32_t childrenPerBucketHalf = childrenPerBucket >> 1;

                uint32_t bucketStart = 0;
                for (uint32_t bucket = 0; bucket < bucketCount; ++bucket)
                {
                    const uint32_t firstChild = childrenPerBucket * bucket;
                    uint32_t sizes[2] = {};
                    for (uint32_t i = 0; i < childrenPerBucketHalf; ++i)
                    {
                        sizes[0] += childSizes[firstChild + i];
                        sizes[1] += childSizes[firstChild + i + childrenPerBucketHalf];
                    }
                    std::span<uint32_t> whole = indices.subspan(bucketStart, sizes[0] + sizes[1]);
                    std::span<uint32_t> left = indices.subspan(bucketStart, sizes[0]);
                    std::span<uint32_t> right = indices.subspan(bucketStart + sizes[0], sizes[1]);
                    bucketStart += sizes[0] + sizes[1];

                    auto sortByAxis = [&](uint32_t axis)
                    {
                        std::sort(whole.begin(), whole.end(), [&](uint32_t a, uint32_t b)
                        {
                            return nodes[a].boundsMin[axis] + nodes[a].boundsMax[axis] < nodes[b].boundsMin[axis] + nodes[b].boundsMax[axis];
                        });
                    };

                    float bestCost = std::numeric_limits<float>::max();
                    uint32_t bestAxis = 0;
                    for (uint32_t axis = 0; axis < 3; ++axis)
                    {
                        sortByAxis(axis);
                        const float cost = bvhCost(nodes, left) + bvhCost(nodes, right);
                        if (cost < bestCost)
                        {
                            bestCost = cost;
                            bestAxis = axis;
                        }
                    }
                    if (bestAxis != 2)
                        sortByAxis(bestAxis);
                }
            }
        }

        uint32_t buildHierarchyTopDown(std::vector<IntermediateNode>& nodes, std::span<uint32_t> indices, bool sort)
        {
            const uint32_t count = static_cast<uint32_t>(indices.size());
            if (count == 1)
                return indices[0];

            const uint32_t newRoot = static_cast<uint32_t>(nodes.size());
            nodes.emplace_back();

            if (count <= vg::kHierarchyFanout)
            {
                nodes[newRoot].children.assign(indices.begin(), indices.end());
                return newRoot;
            }

            uint32_t topSize = vg::kHierarchyFanout;
            while (topSize * vg::kHierarchyFanout <= count)
                topSize *= vg::kHierarchyFanout;

            const uint32_t largeChildSize = topSize;
            const uint32_t smallChildSize = topSize / vg::kHierarchyFanout;
            const uint32_t maxExcessPerChild = largeChildSize - smallChildSize;

            std::array<uint32_t, vg::kHierarchyFanout> childSizes{};
            uint32_t excess = count - topSize;
            for (int32_t i = vg::kHierarchyFanout - 1; i >= 0; --i)
            {
                const uint32_t childExcess = std::min(excess, maxExcessPerChild);
                childSizes[i] = smallChildSize + childExcess;
                excess -= childExcess;
            }

            if (sort)
                bvhSortNodes(nodes, indices, childSizes);

            uint32_t offset = 0;
            for (uint32_t i = 0; i < vg::kHierarchyFanout; ++i)
            {
                const uint32_t child = buildHierarchyTopDown(nodes, indices.subspan(offset, childSizes[i]), sort);
                nodes[newRoot].children.push_back(child);
                offset += childSizes[i];
            }
            return newRoot;
        }

        uint32_t buildHierarchyLodRoots(std::vector<IntermediateNode>& nodes, std::span<uint32_t> indices, uint32_t chainLevels)
        {
            const uint32_t count = static_cast<uint32_t>(indices.size());
            if (count == 1)
                return indices[0];

            if (count <= vg::kHierarchyFanout)
            {
                const uint32_t newRoot = static_cast<uint32_t>(nodes.size());
                nodes.emplace_back();
                nodes[newRoot].children.assign(indices.begin(), indices.end());
                return newRoot;
            }

            if (chainLevels == 0)
                return buildHierarchyTopDown(nodes, indices, false);

            const uint32_t newRoot = static_cast<uint32_t>(nodes.size());
            nodes.emplace_back();
            std::vector<uint32_t> children(indices.end() - 3, indices.end());
            children.push_back(buildHierarchyLodRoots(nodes, indices.subspan(0, count - 3), chainLevels - 1));
            nodes[newRoot].children = std::move(children);
            return newRoot;
        }

        class PageBuilder
        {
        public:
            PageBuilder(const MeshletDAG& dag, const MeshletEncodeResult& encoded, const PageBuildSettings& settings)
                : mDag(dag), mEncoded(encoded)
            {
                const uint64_t rootBytes = static_cast<uint64_t>(settings.targetResidencyKb) << 10;
                mMaxRootPages = static_cast<uint32_t>(std::max<uint64_t>(1, (rootBytes + vg::kRootPageSize - 1) / vg::kRootPageSize));
            }

            bool build(vg::PagedGeometry& out)
            {
                if (!validateMaterials())
                    return false;
                if (!assignMeshletsToPages())
                    return false;
                calculateMeshBounds(out.header);
                if (!buildHierarchies(out))
                    return false;
                calculateDependenciesAndFixups(out);
                calculateFinalPageHierarchyDepths(out);
                writePages(out);

                out.header.positionPrecision = mEncoded.positionPrecision;
                out.header.normalPrecision = mEncoded.normalPrecision;
                out.header.tangentPrecision = mEncoded.tangentPrecision;
                out.header.rootPageCount = std::min<uint32_t>(static_cast<uint32_t>(mPages.size()), mMaxRootPages);
                out.header.pageCount = static_cast<uint32_t>(mPages.size());
                out.header.hierarchyNodeCount = static_cast<uint32_t>(out.hierarchyNodes.size());
                out.header.rootNodeIndex = 0;
                out.header.inputVertexCount = mDag.initialVertexCount;
                for (const Meshlet& meshlet : mDag.meshlets)
                {
                    if (meshlet.level == 0)
                        out.header.inputTriangleCount += meshlet.getTriangleCount();
                }
                uint32_t placedMeshlets = 0;
                for (const Page& page : mPages)
                    placedMeshlets += page.meshletCount;
                out.header.meshletCount = placedMeshlets;

                LOG_INFO(
                    "[MeshletPages] {} pages ({} root), {} meshlets, {} hierarchy nodes, root data {} B, streaming data {} B",
                    mPages.size(), out.header.rootPageCount, placedMeshlets, out.hierarchyNodes.size(), out.rootData.size(), out.streamingData.size()
                );
                return true;
            }

        private:
            bool isRootPage(uint32_t pageIndex) const noexcept
            {
                return pageIndex < mMaxRootPages;
            }

            bool validateMaterials() const
            {
                for (const Meshlet& meshlet : mDag.meshlets)
                {
                    for (const MeshletMaterialRange& range : meshlet.materialRanges)
                    {
                        if (range.materialSlot >= vg::kMaxMeshletMaterials)
                        {
                            LOG_ERROR("[MeshletPages] material slot {} exceeds the limit of {}", range.materialSlot, vg::kMaxMeshletMaterials);
                            return false;
                        }
                    }
                }
                return true;
            }

            bool tryAddMeshletToPage(Page& page, uint32_t meshletIndex, bool rootPage) const
            {
                const uint32_t newCount = page.meshletCount + 1;
                const SectionTotals newTotals = page.totals + mEncoded.meshlets[meshletIndex].sizes;
                const uint32_t sizeLimit = rootPage ? vg::kRootPageSize : vg::kStreamingPageSize;
                const uint32_t countLimit = rootPage ? vg::kMaxMeshletsPerRootPage : vg::kMaxMeshletsPerStreamingPage;
                if (calcPageSize(newTotals, newCount) > sizeLimit || newCount > countLimit)
                    return false;
                page.meshletCount = newCount;
                page.totals = newTotals;
                return true;
            }

            std::vector<uint32_t> getGroupPermutation() const
            {
                struct Entry
                {
                    int32_t level;
                    uint32_t morton;
                    uint32_t oldIndex;
                };

                float3 minCenter(std::numeric_limits<float>::max());
                float3 maxCenter(std::numeric_limits<float>::lowest());
                for (const MeshletGroup& group : mDag.groups)
                {
                    minCenter = glm::min(minCenter, group.lodBounds.getCenter());
                    maxCenter = glm::max(maxCenter, group.lodBounds.getCenter());
                }
                const float3 range = maxCenter - minCenter;
                const float maxRange = std::max({ range.x, range.y, range.z });
                const float scale = maxRange > 0.0f ? 1023.0f / maxRange : 0.0f;

                std::vector<Entry> entries(mDag.groups.size());
                for (uint32_t i = 0; i < entries.size(); ++i)
                {
                    const MeshletGroup& group = mDag.groups[i];
                    const float3 scaled = (group.lodBounds.getCenter() - minCenter) * scale + 0.5f;
                    const uint32_t x = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(scaled.x), 0, 1023));
                    const uint32_t y = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(scaled.y), 0, 1023));
                    const uint32_t z = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(scaled.z), 0, 1023));
                    uint32_t morton = (mortonExpand(z) << 2) | (mortonExpand(y) << 1) | mortonExpand(x);
                    if (group.level & 1u)
                        morton ^= 0xFFFFFFFFu;
                    entries[i] = { static_cast<int32_t>(group.level), morton, i };
                }

                std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b)
                {
                    if (a.level != b.level)
                        return a.level > b.level;
                    return a.morton < b.morton;
                });

                std::vector<uint32_t> permutation(entries.size());
                for (size_t i = 0; i < entries.size(); ++i)
                    permutation[i] = entries[i].oldIndex;
                return permutation;
            }

            bool assignMeshletsToPages()
            {
                mMeshletPage.assign(mDag.meshlets.size(), kNone);
                mGroupRanges.assign(mDag.groups.size(), vg::PageRangeKey{});
                mPages.emplace_back();

                for (uint32_t groupIndex : getGroupPermutation())
                {
                    std::vector<uint32_t> members;
                    for (uint32_t meshletIndex : mDag.groups[groupIndex].meshlets)
                    {
                        if (!mDag.meshlets[meshletIndex].vertexIds.empty())
                            members.push_back(meshletIndex);
                    }
                    if (members.empty())
                        continue;

                    std::sort(members.begin(), members.end(), [this](uint32_t a, uint32_t b)
                    {
                        const float3& sa = mDag.meshlets[a].sphereBounds.getCenter();
                        const float3& sb = mDag.meshlets[b].sphereBounds.getCenter();
                        return sa.x + sa.y + sa.z < sb.x + sb.y + sb.z;
                    });

                    uint32_t groupStartPage = kNone;
                    for (uint32_t meshletIndex : members)
                    {
                        bool rootPage = isRootPage(static_cast<uint32_t>(mPages.size()) - 1);
                        if (!tryAddMeshletToPage(mPages.back(), meshletIndex, rootPage))
                        {
                            mPages.emplace_back();
                            rootPage = isRootPage(static_cast<uint32_t>(mPages.size()) - 1);
                            if (!tryAddMeshletToPage(mPages.back(), meshletIndex, rootPage))
                            {
                                LOG_ERROR("[MeshletPages] meshlet {} does not fit in an empty page", meshletIndex);
                                return false;
                            }
                        }

                        Page& page = mPages.back();
                        const uint32_t pageIndex = static_cast<uint32_t>(mPages.size()) - 1;
                        if (page.partsCount == 0 || mParts[page.partsStart + page.partsCount - 1].groupIndex != groupIndex)
                        {
                            if (page.partsCount == 0)
                                page.partsStart = static_cast<uint32_t>(mParts.size());
                            ++page.partsCount;
                            mParts.emplace_back();
                            mParts.back().groupIndex = groupIndex;
                        }

                        Part& part = mParts.back();
                        if (part.meshlets.empty())
                        {
                            part.pageMeshletOffset = page.meshletCount - 1;
                            part.pageIndex = pageIndex;
                        }
                        part.meshlets.push_back(meshletIndex);
                        mMeshletPage[meshletIndex] = pageIndex;
                        if (groupStartPage == kNone)
                            groupStartPage = pageIndex;
                    }

                    const uint32_t pageCount = static_cast<uint32_t>(mPages.size()) - groupStartPage;
                    if (pageCount > vg::kMaxPagesPerGroup)
                    {
                        LOG_ERROR("[MeshletPages] group {} spans {} pages, the limit is {}", groupIndex, pageCount, vg::kMaxPagesPerGroup);
                        return false;
                    }
                    mGroupRanges[groupIndex] = vg::PageRangeKey::make(groupStartPage, pageCount, mPages.size() > mMaxRootPages);
                }

                if (mParts.empty())
                {
                    LOG_ERROR("[MeshletPages] no meshlets to place");
                    return false;
                }
                if (mPages.size() > vg::kMaxPages)
                {
                    LOG_ERROR("[MeshletPages] {} pages exceed the limit of {}", mPages.size(), vg::kMaxPages);
                    return false;
                }

                for (Part& part : mParts)
                {
                    for (uint32_t meshletIndex : part.meshlets)
                    {
                        const MeshletEncodingInfo& info = mEncoded.meshlets[meshletIndex];
                        for (uint32_t axis = 0; axis < 3; ++axis)
                        {
                            part.boundsMin[axis] = std::min(part.boundsMin[axis], info.boundsMin[axis]);
                            part.boundsMax[axis] = std::max(part.boundsMax[axis], info.boundsMax[axis]);
                        }
                        part.minLodError = std::min(part.minLodError, mDag.meshlets[meshletIndex].lodError);
                    }
                }
                return true;
            }

            void calculateMeshBounds(vg::MetadataHeader& header) const
            {
                float3 boundsMin(std::numeric_limits<float>::max());
                float3 boundsMax(std::numeric_limits<float>::lowest());
                for (size_t i = 0; i < mDag.meshlets.size(); ++i)
                {
                    if (mDag.meshlets[i].level != 0 || mDag.meshlets[i].vertexIds.empty())
                        continue;
                    for (uint32_t axis = 0; axis < 3; ++axis)
                    {
                        boundsMin[axis] = std::min(boundsMin[axis], mEncoded.meshlets[i].boundsMin[axis]);
                        boundsMax[axis] = std::max(boundsMax[axis], mEncoded.meshlets[i].boundsMax[axis]);
                    }
                }
                const float3 origin = (boundsMin + boundsMax) * 0.5f;
                const float3 extent = (boundsMax - boundsMin) * 0.5f;

                float radius = 0.0f;
                for (const Part& part : mParts)
                {
                    for (uint32_t meshletIndex : part.meshlets)
                    {
                        const Spheref& sphere = mDag.meshlets[meshletIndex].sphereBounds;
                        radius = std::max(radius, glm::length(sphere.getCenter() - origin) + sphere.getRadius());
                    }
                }

                header.boundsOrigin = origin;
                header.boundsExtent = extent;
                header.boundsRadius = radius;
            }

            uint32_t buildHierarchyRecursive(std::vector<HierarchyBuildNode>& hierarchyNodes, const std::vector<IntermediateNode>& nodes, uint32_t nodeIndex)
            {
                const uint32_t hierarchyIndex = static_cast<uint32_t>(hierarchyNodes.size());
                hierarchyNodes.emplace_back();

                const std::vector<uint32_t>& children = nodes[nodeIndex].children;
                assert(children.size() <= vg::kHierarchyFanout);
                for (uint32_t slot = 0; slot < children.size(); ++slot)
                {
                    const IntermediateNode& child = nodes[children[slot]];
                    if (child.isLeaf())
                    {
                        Part& part = mParts[child.partIndex];
                        const MeshletGroup& group = mDag.groups[part.groupIndex];
                        HierarchyBuildNode& node = hierarchyNodes[hierarchyIndex];
                        node.lodBounds[slot] = group.lodBounds;
                        node.boundsMin[slot] = part.boundsMin;
                        node.boundsMax[slot] = part.boundsMax;
                        node.minLodError[slot] = part.minLodError;
                        node.maxParentLodError[slot] = group.parentLodError;
                        node.meshletCount[slot] = static_cast<uint32_t>(part.meshlets.size());
                        node.partIndex[slot] = child.partIndex;
                        part.hierarchyRefs.push_back({ hierarchyIndex, slot });
                    }
                    else
                    {
                        const uint32_t childHierarchy = buildHierarchyRecursive(hierarchyNodes, nodes, children[slot]);
                        const HierarchyBuildNode& childNode = hierarchyNodes[childHierarchy];

                        float3 boundsMin(std::numeric_limits<float>::max());
                        float3 boundsMax(std::numeric_limits<float>::lowest());
                        float minLodError = std::numeric_limits<float>::max();
                        float maxParentLodError = 0.0f;
                        Spheref lodSphere;
                        for (uint32_t grand = 0; grand < vg::kHierarchyFanout && childNode.meshletCount[grand] != 0; ++grand)
                        {
                            boundsMin = glm::min(boundsMin, childNode.boundsMin[grand]);
                            boundsMax = glm::max(boundsMax, childNode.boundsMax[grand]);
                            minLodError = std::min(minLodError, childNode.minLodError[grand]);
                            maxParentLodError = std::max(maxParentLodError, childNode.maxParentLodError[grand]);
                            lodSphere += childNode.lodBounds[grand];
                        }

                        HierarchyBuildNode& node = hierarchyNodes[hierarchyIndex];
                        node.lodBounds[slot] = lodSphere;
                        node.boundsMin[slot] = boundsMin;
                        node.boundsMax[slot] = boundsMax;
                        node.minLodError[slot] = minLodError;
                        node.maxParentLodError[slot] = maxParentLodError;
                        node.childNode[slot] = childHierarchy;
                        node.meshletCount[slot] = vg::kMaxMeshletsPerGroup;
                    }
                }
                return hierarchyIndex;
            }

            void calculatePartDepths(const std::vector<HierarchyBuildNode>& hierarchyNodes, uint32_t nodeIndex, uint32_t depth)
            {
                const HierarchyBuildNode& node = hierarchyNodes[nodeIndex];
                for (uint32_t slot = 0; slot < vg::kHierarchyFanout; ++slot)
                {
                    if (node.meshletCount[slot] == 0)
                        continue;
                    if (node.partIndex[slot] != kNone)
                    {
                        Page& page = mPages[mParts[node.partIndex[slot]].pageIndex];
                        page.maxHierarchyPartDepth = std::max(page.maxHierarchyPartDepth, depth);
                    }
                    else
                    {
                        calculatePartDepths(hierarchyNodes, node.childNode[slot], depth + 1);
                    }
                }
            }

            bool buildHierarchies(vg::PagedGeometry& out)
            {
                std::vector<IntermediateNode> nodes;
                uint32_t maxLevel = 0;
                for (const MeshletGroup& group : mDag.groups)
                    maxLevel = std::max(maxLevel, group.level);
                std::vector<std::vector<uint32_t>> nodesByLevel(maxLevel + 1);

                for (uint32_t partIndex = 0; partIndex < mParts.size(); ++partIndex)
                {
                    const Part& part = mParts[partIndex];
                    const uint32_t nodeIndex = static_cast<uint32_t>(nodes.size());
                    IntermediateNode& node = nodes.emplace_back();
                    node.partIndex = partIndex;
                    for (uint32_t axis = 0; axis < 3; ++axis)
                    {
                        node.boundsMin[axis] = part.boundsMin[axis];
                        node.boundsMax[axis] = part.boundsMax[axis];
                    }
                    nodesByLevel[mDag.groups[part.groupIndex].level].push_back(nodeIndex);
                }

                uint32_t rootIndex;
                if (mParts.size() == 1)
                {
                    rootIndex = static_cast<uint32_t>(nodes.size());
                    nodes.emplace_back();
                    nodes[rootIndex].children.push_back(0);
                }
                else
                {
                    std::vector<uint32_t> levelRoots;
                    for (std::vector<uint32_t>& levelNodes : nodesByLevel)
                    {
                        if (levelNodes.empty())
                            continue;
                        const uint32_t levelRoot = buildHierarchyTopDown(nodes, levelNodes, true);
                        if (nodes[levelRoot].isLeaf() || nodes[levelRoot].children.size() == vg::kHierarchyFanout)
                            levelRoots.push_back(levelRoot);
                        else
                            levelRoots.insert(levelRoots.end(), nodes[levelRoot].children.begin(), nodes[levelRoot].children.end());
                    }
                    rootIndex = buildHierarchyLodRoots(nodes, levelRoots, 1);
                }

                std::vector<HierarchyBuildNode> hierarchyNodes;
                buildHierarchyRecursive(hierarchyNodes, nodes, rootIndex);
                if (hierarchyNodes.size() > vg::kMaxHierarchyNodes)
                {
                    LOG_ERROR("[MeshletPages] {} hierarchy nodes exceed the limit of {}", hierarchyNodes.size(), vg::kMaxHierarchyNodes);
                    return false;
                }
                calculatePartDepths(hierarchyNodes, 0, 0);

                out.hierarchyNodes.resize(hierarchyNodes.size());
                for (size_t i = 0; i < hierarchyNodes.size(); ++i)
                {
                    const HierarchyBuildNode& source = hierarchyNodes[i];
                    vg::HierarchyNode& packed = out.hierarchyNodes[i];
                    std::memset(&packed, 0, sizeof(packed));
                    for (uint32_t slot = 0; slot < vg::kHierarchyFanout; ++slot)
                    {
                        if (source.meshletCount[slot] == 0)
                            continue;

                        packed.lodBounds[slot] = float4(source.lodBounds[slot].getCenter(), source.lodBounds[slot].getRadius());
                        packed.centerAndErrors[slot].boxBoundsCenter = (source.boundsMin[slot] + source.boundsMax[slot]) * 0.5f;
                        packed.extentAndChild[slot].boxBoundsExtent = (source.boundsMax[slot] - source.boundsMin[slot]) * 0.5f;
                        packed.centerAndErrors[slot].errors = packNodeErrors(
                            float32ToFloat16(source.maxParentLodError[slot]), float32ToFloat16(source.minLodError[slot]));

                        if (source.partIndex[slot] != kNone)
                        {
                            const Part& part = mParts[source.partIndex[slot]];
                            packed.extentAndChild[slot].childReference = vg::kInvalidChildReference;
                            packed.pageRangeAndPart[slot].pageRangeKey = mGroupRanges[part.groupIndex].value;
                            packed.pageRangeAndPart[slot].meshletCountAndAssembly = packNodeMeshletCount(source.meshletCount[slot]);
                        }
                        else
                        {
                            packed.extentAndChild[slot].childReference = source.childNode[slot];
                            packed.pageRangeAndPart[slot].pageRangeKey = vg::kInteriorSlotPageRangeKey;
                            packed.pageRangeAndPart[slot].meshletCountAndAssembly = vg::kNoAssemblyTransform;
                        }
                    }
                }
                return true;
            }

            template <typename F>
            bool trueForStreamingPages(vg::PageRangeKey range, F&& fn) const
            {
                for (uint32_t page = range.getStartPage(); page < range.getStartPage() + range.getPageCount(); ++page)
                {
                    if (isRootPage(page))
                        continue;
                    if (!fn(page))
                        return false;
                }
                return true;
            }

            void calculateDependenciesAndFixups(vg::PagedGeometry& out)
            {
                const uint32_t pageCount = static_cast<uint32_t>(mPages.size());
                mFixups.assign(pageCount, PageFixups{});

                std::vector<std::vector<uint32_t>> groupToParts(mDag.groups.size());
                std::vector<std::vector<uint32_t>> groupToParentParts(mDag.groups.size());
                for (uint32_t partIndex = 0; partIndex < mParts.size(); ++partIndex)
                {
                    const Part& part = mParts[partIndex];
                    groupToParts[part.groupIndex].push_back(partIndex);
                    for (uint32_t meshletIndex : part.meshlets)
                    {
                        const uint32_t generating = mDag.meshlets[meshletIndex].generatingGroup;
                        if (generating == kInvalidGroupIndex)
                            continue;
                        std::vector<uint32_t>& parents = groupToParentParts[generating];
                        if (std::find(parents.begin(), parents.end(), partIndex) == parents.end())
                            parents.push_back(partIndex);
                    }
                }

                struct PartFixupRef
                {
                    uint32_t pageIndex = kNone;
                    uint32_t partFixupIndex = kNone;
                };
                std::vector<PartFixupRef> partToPartFixup(mParts.size());

                for (uint32_t groupIndex = 0; groupIndex < mDag.groups.size(); ++groupIndex)
                {
                    const vg::PageRangeKey range = mGroupRanges[groupIndex];
                    if (range.isEmpty())
                        continue;

                    const uint32_t lastPage = range.getStartPage() + range.getPageCount() - 1;
                    for (uint32_t page = range.getStartPage(); page <= lastPage; ++page)
                    {
                        if (page < lastPage && !isRootPage(page))
                        {
                            std::vector<uint16_t>& reconsider = mFixups[page].reconsiderPages;
                            if (std::find(reconsider.begin(), reconsider.end(), lastPage) == reconsider.end())
                                reconsider.push_back(static_cast<uint16_t>(lastPage));
                        }

                        for (uint32_t parentPartIndex : groupToParentParts[groupIndex])
                        {
                            const vg::PageRangeKey parentRange = mGroupRanges[mParts[parentPartIndex].groupIndex];
                            for (uint32_t parentPage = parentRange.getStartPage(); parentPage < parentRange.getStartPage() + parentRange.getPageCount(); ++parentPage)
                            {
                                if (parentPage == page)
                                    continue;
                                std::vector<uint16_t>& dependencies = mPages[page].dependencies;
                                if (std::find(dependencies.begin(), dependencies.end(), parentPage) == dependencies.end())
                                    dependencies.push_back(static_cast<uint16_t>(parentPage));
                            }
                        }
                    }

                    PageFixups& lastFixups = mFixups[lastPage];
                    GroupFixupData& groupFixup = lastFixups.groupFixups.emplace_back();
                    groupFixup.groupIndex = groupIndex;
                    groupFixup.pageRangeKey = range.value;
                    groupFixup.firstPartFixup = static_cast<uint32_t>(lastFixups.partFixups.size());

                    for (uint32_t partIndex : groupToParts[groupIndex])
                    {
                        const Part& part = mParts[partIndex];
                        partToPartFixup[partIndex] = { lastPage, static_cast<uint32_t>(lastFixups.partFixups.size()) };
                        PartFixupData& partFixup = lastFixups.partFixups.emplace_back();
                        partFixup.pageIndex = part.pageIndex;
                        partFixup.startMeshletIndex = part.pageMeshletOffset;
                        partFixup.hierarchyLocations = part.hierarchyRefs;
                    }
                    groupFixup.partFixupCount = static_cast<uint32_t>(lastFixups.partFixups.size()) - groupFixup.firstPartFixup;
                }

                for (uint32_t pageIndex = 0; pageIndex < pageCount; ++pageIndex)
                {
                    for (GroupFixupData& groupFixup : mFixups[pageIndex].groupFixups)
                    {
                        const vg::PageRangeKey range{ groupFixup.pageRangeKey };
                        const uint32_t lastPage = range.getStartPage() + range.getPageCount() - 1;
                        if (isRootPage(lastPage))
                            continue;

                        for (uint32_t parentPartIndex : groupToParentParts[groupFixup.groupIndex])
                        {
                            const Part& parentPart = mParts[parentPartIndex];
                            ParentFixupData& parentFixup = groupFixup.parentFixups.emplace_back();
                            parentFixup.pageIndex = parentPart.pageIndex;
                            parentFixup.partFixupPageIndex = partToPartFixup[parentPartIndex].pageIndex;
                            parentFixup.partFixupIndex = partToPartFixup[parentPartIndex].partFixupIndex;
                            ++mFixups[parentFixup.partFixupPageIndex].partFixups[parentFixup.partFixupIndex].leafCounter;

                            for (uint32_t i = 0; i < parentPart.meshlets.size(); ++i)
                            {
                                if (mDag.meshlets[parentPart.meshlets[i]].generatingGroup == groupFixup.groupIndex)
                                    parentFixup.meshletIndices.push_back(static_cast<uint8_t>(parentPart.pageMeshletOffset + i));
                            }
                        }
                    }
                }

                for (const PageFixups& fixups : mFixups)
                {
                    for (const PartFixupData& partFixup : fixups.partFixups)
                    {
                        if (partFixup.leafCounter == 0)
                            continue;
                        for (const HierarchyRef& location : partFixup.hierarchyLocations)
                            out.hierarchyNodes[location.node].centerAndErrors[location.slot].errors |= vg::kNegativeMinLodErrorBit;
                    }
                }

                out.pageStates.assign(pageCount, vg::PageState{});
                for (uint32_t pageIndex = 0; pageIndex < pageCount; ++pageIndex)
                {
                    vg::PageState& state = out.pageStates[pageIndex];
                    state.firstDependency = static_cast<uint32_t>(out.pageDependencies.size());
                    state.dependencyCount = static_cast<uint16_t>(mPages[pageIndex].dependencies.size());
                    out.pageDependencies.insert(out.pageDependencies.end(), mPages[pageIndex].dependencies.begin(), mPages[pageIndex].dependencies.end());
                }
            }

            void calculateFinalPageHierarchyDepths(vg::PagedGeometry& out)
            {
                for (uint32_t pageIndex = 0; pageIndex < mPages.size(); ++pageIndex)
                {
                    Page& page = mPages[pageIndex];
                    page.maxHierarchyDepth = std::max(page.maxHierarchyDepth, page.maxHierarchyPartDepth);

                    uint32_t dependencyMaxDepth = 0;
                    uint32_t dependencyMaxDepthIndex = kNone;
                    const vg::PageState& state = out.pageStates[pageIndex];
                    for (uint32_t i = 0; i < state.dependencyCount; ++i)
                    {
                        const uint32_t dependencyPage = out.pageDependencies[state.firstDependency + i];
                        const uint32_t depth = mPages[dependencyPage].maxHierarchyDepth;
                        if (depth >= dependencyMaxDepth)
                        {
                            dependencyMaxDepth = depth;
                            dependencyMaxDepthIndex = i;
                        }
                    }

                    if (dependencyMaxDepthIndex != kNone && dependencyMaxDepth < page.maxHierarchyPartDepth)
                    {
                        const uint32_t dependencyPage = out.pageDependencies[state.firstDependency + dependencyMaxDepthIndex];
                        mPages[dependencyPage].maxHierarchyDepth = page.maxHierarchyPartDepth;
                    }
                }
            }

            std::vector<uint8_t> buildFixupChunk(const PageFixups& fixups, uint32_t meshletCount) const
            {
                uint32_t parentFixupCount = 0;
                uint32_t hierarchyLocationCount = 0;
                uint32_t meshletIndexCount = 0;
                for (const GroupFixupData& groupFixup : fixups.groupFixups)
                {
                    parentFixupCount += static_cast<uint32_t>(groupFixup.parentFixups.size());
                    for (const ParentFixupData& parentFixup : groupFixup.parentFixups)
                        meshletIndexCount += static_cast<uint32_t>(parentFixup.meshletIndices.size());
                }
                for (const PartFixupData& partFixup : fixups.partFixups)
                    hierarchyLocationCount += static_cast<uint32_t>(partFixup.hierarchyLocations.size());

                const uint32_t groupFixupCount = static_cast<uint32_t>(fixups.groupFixups.size());
                const uint32_t partFixupCount = static_cast<uint32_t>(fixups.partFixups.size());
                const uint32_t reconsiderCount = static_cast<uint32_t>(fixups.reconsiderPages.size());
                std::vector<uint8_t> bytes(vg::getFixupChunkSize(
                    groupFixupCount, partFixupCount, parentFixupCount, hierarchyLocationCount, reconsiderCount, meshletIndexCount), 0);

                uint8_t* base = bytes.data();
                vg::FixupChunkHeader header{};
                header.magic = vg::kFixupMagic;
                header.groupFixupCount = static_cast<uint16_t>(groupFixupCount);
                header.partFixupCount = static_cast<uint16_t>(partFixupCount);
                header.meshletCount = static_cast<uint16_t>(meshletCount);
                header.reconsiderPageCount = static_cast<uint16_t>(reconsiderCount);
                header.parentFixupCount = parentFixupCount;
                header.hierarchyLocationCount = hierarchyLocationCount;
                header.meshletIndexCount = meshletIndexCount;
                std::memcpy(base, &header, sizeof(header));

                uint8_t* groupBase = base + sizeof(vg::FixupChunkHeader);
                uint8_t* partBase = groupBase + groupFixupCount * sizeof(vg::GroupFixup);
                uint8_t* parentBase = partBase + partFixupCount * sizeof(vg::PartFixup);
                uint8_t* locationBase = parentBase + parentFixupCount * sizeof(vg::ParentFixup);
                uint8_t* reconsiderBase = locationBase + hierarchyLocationCount * sizeof(uint32_t);
                uint8_t* meshletIndexBase = reconsiderBase + reconsiderCount * sizeof(uint16_t);

                uint32_t nextParent = 0;
                uint32_t nextMeshletIndex = 0;
                for (uint32_t i = 0; i < groupFixupCount; ++i)
                {
                    const GroupFixupData& source = fixups.groupFixups[i];
                    vg::GroupFixup groupFixup{};
                    groupFixup.pageRangeKey = source.pageRangeKey;
                    groupFixup.flags = 0;
                    groupFixup.firstPartFixup = static_cast<uint16_t>(source.firstPartFixup);
                    groupFixup.partFixupCount = static_cast<uint16_t>(source.partFixupCount);
                    groupFixup.firstParentFixup = static_cast<uint16_t>(nextParent);
                    groupFixup.parentFixupCount = static_cast<uint16_t>(source.parentFixups.size());
                    std::memcpy(groupBase + i * sizeof(vg::GroupFixup), &groupFixup, sizeof(groupFixup));

                    for (const ParentFixupData& parentSource : source.parentFixups)
                    {
                        vg::ParentFixup parentFixup{};
                        parentFixup.pageIndex = static_cast<uint16_t>(parentSource.pageIndex);
                        parentFixup.partFixupPageIndex = static_cast<uint16_t>(parentSource.partFixupPageIndex);
                        parentFixup.partFixupIndex = static_cast<uint16_t>(parentSource.partFixupIndex);
                        parentFixup.meshletIndexCount = static_cast<uint16_t>(parentSource.meshletIndices.size());
                        parentFixup.firstMeshletIndex = static_cast<uint16_t>(nextMeshletIndex);
                        std::memcpy(parentBase + nextParent * sizeof(vg::ParentFixup), &parentFixup, sizeof(parentFixup));
                        ++nextParent;

                        for (uint8_t meshletIndex : parentSource.meshletIndices)
                            meshletIndexBase[nextMeshletIndex++] = meshletIndex;
                    }
                }

                uint32_t nextLocation = 0;
                for (uint32_t i = 0; i < partFixupCount; ++i)
                {
                    const PartFixupData& source = fixups.partFixups[i];
                    assert(source.leafCounter <= 0xFF && source.startMeshletIndex <= 0xFF);
                    vg::PartFixup partFixup{};
                    partFixup.pageIndex = static_cast<uint16_t>(source.pageIndex);
                    partFixup.startMeshletIndex = static_cast<uint8_t>(source.startMeshletIndex);
                    partFixup.leafCounter = static_cast<uint8_t>(source.leafCounter);
                    partFixup.firstHierarchyLocation = nextLocation;
                    partFixup.hierarchyLocationCount = static_cast<uint32_t>(source.hierarchyLocations.size());
                    std::memcpy(partBase + i * sizeof(vg::PartFixup), &partFixup, sizeof(partFixup));

                    for (const HierarchyRef& location : source.hierarchyLocations)
                    {
                        const uint32_t packed = packHierarchyLocation(location.node, location.slot);
                        std::memcpy(locationBase + nextLocation * sizeof(uint32_t), &packed, sizeof(packed));
                        ++nextLocation;
                    }
                }

                for (uint32_t i = 0; i < reconsiderCount; ++i)
                    std::memcpy(reconsiderBase + i * sizeof(uint16_t), &fixups.reconsiderPages[i], sizeof(uint16_t));
                return bytes;
            }

            float3 getVertexNormal(uint32_t vertexId) const
            {
                if (mDag.vertices.normals.empty())
                    return float3(0.0f, 0.0f, 1.0f);
                const float3 normal = mDag.vertices.normals[vertexId];
                const float length = glm::length(normal);
                return length > 1e-8f ? normal / length : float3(0.0f, 0.0f, 1.0f);
            }

            static std::vector<uint32_t> packVertReuseBatchInfo(const std::vector<std::vector<uint8_t>>& batchTriangleCounts)
            {
                uint32_t totalBits = 0;
                for (const std::vector<uint8_t>& batches : batchTriangleCounts)
                    totalBits += 4 + static_cast<uint32_t>(batches.size()) * 5;
                if (batchTriangleCounts.size() < 3)
                    totalBits += 4 * (3 - static_cast<uint32_t>(batchTriangleCounts.size()));

                std::vector<uint32_t> words((totalBits + 31) / 32 + 1, 0u);
                uint32_t arrayBit = 0;
                uint32_t triangleBit = std::max<uint32_t>(static_cast<uint32_t>(batchTriangleCounts.size()), 3u) * 4;
                for (const std::vector<uint8_t>& batches : batchTriangleCounts)
                {
                    appendBits(words, arrayBit, static_cast<uint32_t>(batches.size()), 4);
                    for (uint8_t batch : batches)
                        appendBits(words, triangleBit, static_cast<uint32_t>(batch) - 1u, 5);
                }
                words.resize((totalBits + 31) / 32);
                return words;
            }

            void writePage(
                uint32_t pageIndex, std::vector<uint8_t>& pageBytes) const
            {
                const Page& page = mPages[pageIndex];
                const uint32_t meshletCount = page.meshletCount;

                std::vector<uint32_t> pageMeshlets;
                for (uint32_t p = 0; p < page.partsCount; ++p)
                    pageMeshlets.insert(pageMeshlets.end(), mParts[page.partsStart + p].meshlets.begin(), mParts[page.partsStart + p].meshlets.end());
                assert(pageMeshlets.size() == meshletCount);

                const uint32_t meshletSectionOffset = vg::kPageHeaderSize;
                const uint32_t materialTableOffset = meshletSectionOffset + meshletCount * static_cast<uint32_t>(sizeof(vg::MeshletHeader));
                const uint32_t vertReuseOffset = materialTableOffset + alignUp(page.totals.materialTable, 16);
                const uint32_t decodeInfoOffset = vertReuseOffset + alignUp(page.totals.vertReuse, 16);
                const uint32_t indexOffset = decodeInfoOffset + alignUp(page.totals.decodeInfo, 16);
                const uint32_t positionOffset = indexOffset + page.totals.index;
                const uint32_t attributeOffset = positionOffset + page.totals.position;
                const uint32_t pageSize = attributeOffset + page.totals.attribute;
                assert(pageSize == calcPageSize(page.totals, meshletCount));

                pageBytes.assign(pageSize, 0);
                const uint32_t headerWord = meshletCount;
                std::memcpy(pageBytes.data(), &headerWord, sizeof(headerWord));

                std::vector<vg::MeshletHeader> headers(meshletCount);
                uint32_t materialCursor = materialTableOffset;
                uint32_t vertReuseCursor = vertReuseOffset;
                uint32_t decodeCursor = decodeInfoOffset;
                uint32_t indexCursor = indexOffset;
                uint32_t positionCursor = positionOffset;
                uint32_t attributeCursor = attributeOffset;

                for (uint32_t local = 0; local < meshletCount; ++local)
                {
                    const uint32_t meshletIndex = pageMeshlets[local];
                    const Meshlet& meshlet = mDag.meshlets[meshletIndex];
                    const MeshletEncodingInfo& info = mEncoded.meshlets[meshletIndex];
                    const MeshletGroup& group = mDag.groups[meshlet.group];
                    vg::MeshletHeader& header = headers[local];
                    std::memset(&header, 0, sizeof(header));

                    const uint32_t vertexCount = static_cast<uint32_t>(meshlet.vertexIds.size());
                    const uint32_t triangleCount = meshlet.getTriangleCount();
                    header.setVertexCount(vertexCount);
                    header.setTriangleCount(triangleCount);
                    for (uint32_t channel = 0; channel < 4; ++channel)
                    {
                        header.setColorMin(channel, static_cast<uint32_t>(info.colorMin[channel]));
                        header.setColorBits(channel, info.colorBits[channel]);
                    }
                    header.setGroupIndex(meshlet.group);

                    header.posStart = info.positionStart;
                    for (uint32_t axis = 0; axis < 3; ++axis)
                        header.setPositionBits(axis, info.positionBits[axis]);
                    header.boxBoundsCenter = (info.boundsMin + info.boundsMax) * 0.5f;
                    header.boxBoundsExtent = (info.boundsMax - info.boundsMin) * 0.5f;
                    header.setBitsPerIndex(info.bitsPerIndex);
                    header.setPositionPrecision(info.positionPrecision);
                    header.setNormalPrecision(info.normalPrecision);
                    header.setTangentPrecision(info.tangentPrecision);
                    header.lodBounds = float4(meshlet.lodBounds.getCenter(), meshlet.lodBounds.getRadius());
                    header.setLodErrorHalf(float32ToFloat16(meshlet.lodError));
                    header.setEdgeLengthHalf(float32ToFloat16(info.edgeLength));
                    header.setParentLodErrorHalf(float32ToFloat16(group.parentLodError));

                    // Pack object-space normal cone (int8 xyz axis + uint8 sin(halfAngle) cutoff).
                    {
                        std::array<float3, vg::kMaxMeshletTriangles> faceNormals{};
                        uint32_t validNormals = 0;
                        float3 axisSum(0.0f);
                        for (uint32_t t = 0; t < triangleCount; ++t)
                        {
                            const uint32_t v0 = meshlet.vertexIds[meshlet.triangleIndices[t * 3u + 0u]];
                            const uint32_t v1 = meshlet.vertexIds[meshlet.triangleIndices[t * 3u + 1u]];
                            const uint32_t v2 = meshlet.vertexIds[meshlet.triangleIndices[t * 3u + 2u]];
                            const float3 n = glm::cross(
                                mDag.vertices.positions[v1] - mDag.vertices.positions[v0],
                                mDag.vertices.positions[v2] - mDag.vertices.positions[v0]);
                            const float len = glm::length(n);
                            if (len > 1e-12f)
                            {
                                const float3 unitN = n / len;
                                faceNormals[validNormals++] = unitN;
                                axisSum += unitN;
                            }
                        }

                        const float axisLen = glm::length(axisSum);
                        if (validNormals > 0 && axisLen > 1e-6f)
                        {
                            const float3 axis = axisSum / axisLen;
                            const int32_t qx = std::clamp(static_cast<int32_t>(std::lround(axis.x * 127.0f)), -127, 127);
                            const int32_t qy = std::clamp(static_cast<int32_t>(std::lround(axis.y * 127.0f)), -127, 127);
                            const int32_t qz = std::clamp(static_cast<int32_t>(std::lround(axis.z * 127.0f)), -127, 127);
                            const float3 quantAxis = glm::normalize(float3(float(qx), float(qy), float(qz)));
                            float minDot = 1.0f;
                            for (uint32_t t = 0; t < validNormals; ++t)
                                minDot = std::min(minDot, glm::dot(faceNormals[t], quantAxis));

                            if (minDot > 0.05f)
                            {
                                const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - minDot * minDot));
                                const uint32_t cutoffByte = static_cast<uint32_t>(std::clamp(std::ceil(sinTheta * 255.0f) + 1.0f, 1.0f, 255.0f));
                                if (cutoffByte < 255u)
                                {
                                    header.normalCone = (static_cast<uint32_t>(static_cast<uint8_t>(qx)) & 0xFFu)
                                        | ((static_cast<uint32_t>(static_cast<uint8_t>(qy)) & 0xFFu) << 8u)
                                        | ((static_cast<uint32_t>(static_cast<uint8_t>(qz)) & 0xFFu) << 16u)
                                        | (cutoffByte << 24u);
                                }
                            }
                        }
                    }

                    uint32_t flags = vg::kMeshletFlagStreamingLeaf | vg::kMeshletFlagRootLeaf;
                    if (!mGroupRanges[meshlet.group].hasStreamingPages())
                        flags |= vg::kMeshletFlagRootGroup;
                    if (meshlet.generatingGroup != kInvalidGroupIndex)
                    {
                        bool containsCurrentPage = false;
                        const bool allResident = trueForStreamingPages(mGroupRanges[meshlet.generatingGroup], [&](uint32_t streamingPage)
                        {
                            if (streamingPage == pageIndex)
                            {
                                containsCurrentPage = true;
                                return true;
                            }
                            return false;
                        });
                        if (allResident)
                        {
                            flags &= ~vg::kMeshletFlagStreamingLeaf;
                            if (!containsCurrentPage)
                                flags &= ~vg::kMeshletFlagRootLeaf;
                        }
                    }
                    else
                    {
                        flags |= vg::kMeshletFlagFullLeaf;
                    }
                    header.setFlags(flags);

                    header.setAttributeOffset(attributeCursor);
                    header.setBitsPerAttribute(info.bitsPerAttribute);
                    header.setDecodeInfoOffset(decodeCursor);
                    header.setHasTangents(mEncoded.hasTangents);
                    header.setTexCoordCount(mEncoded.texCoordCount);
                    header.setColorMode(info.colorMode);
                    uint32_t texCoordBitOffset = 0;
                    for (uint32_t texCoordIndex = 0; texCoordIndex < mEncoded.texCoordCount; ++texCoordIndex)
                    {
                        header.setTexCoordBitOffset(texCoordIndex, texCoordBitOffset);
                        texCoordBitOffset += info.texCoords[texCoordIndex].bits[0] + info.texCoords[texCoordIndex].bits[1];
                    }
                    header.setPositionOffset(positionCursor);
                    header.setIndexOffset(indexCursor);

                    const uint32_t rangeCount = static_cast<uint32_t>(meshlet.materialRanges.size());
                    if (rangeCount <= 3)
                    {
                        const MeshletMaterialRange* r = meshlet.materialRanges.data();
                        const uint32_t length0 = r[0].triangleCount;
                        const uint32_t length1 = rangeCount > 1 ? r[1].triangleCount : 0;
                        header.materialInfo = packMaterialFastPath(
                            length0, r[0].materialSlot, length1, rangeCount > 1 ? r[1].materialSlot : 0, rangeCount > 2 ? r[2].materialSlot : 0);
                    }
                    else
                    {
                        header.materialInfo = packMaterialSlowPath((materialCursor) >> 2, rangeCount);
                        for (const MeshletMaterialRange& range : meshlet.materialRanges)
                        {
                            const uint32_t entry = packMaterialTableRange(range.triangleStart, range.triangleCount, range.materialSlot);
                            std::memcpy(pageBytes.data() + materialCursor, &entry, sizeof(entry));
                            materialCursor += sizeof(uint32_t);
                        }
                    }

                    const std::vector<uint32_t> batchInfo = packVertReuseBatchInfo(info.batchTriangleCounts);
                    if (rangeCount <= 3)
                    {
                        assert(batchInfo.size() <= 4);
                        for (size_t i = 0; i < batchInfo.size(); ++i)
                            header.vertReuseBatchInfo[i] = batchInfo[i];
                    }
                    else
                    {
                        header.vertReuseBatchInfo[0] = vertReuseCursor >> 2;
                        header.vertReuseBatchInfo[1] = rangeCount;
                        std::memcpy(pageBytes.data() + vertReuseCursor, batchInfo.data(), batchInfo.size() * sizeof(uint32_t));
                        vertReuseCursor += static_cast<uint32_t>(batchInfo.size() * sizeof(uint32_t));
                    }

                    for (uint32_t texCoordIndex = 0; texCoordIndex < mEncoded.texCoordCount; ++texCoordIndex)
                    {
                        const uint32_t words[2] = {
                            (info.texCoords[texCoordIndex].min[0] << 5) | info.texCoords[texCoordIndex].bits[0],
                            (info.texCoords[texCoordIndex].min[1] << 5) | info.texCoords[texCoordIndex].bits[1]
                        };
                        std::memcpy(pageBytes.data() + decodeCursor, words, sizeof(words));
                        decodeCursor += sizeof(words);
                    }

                    std::vector<uint8_t> stream;
                    {
                        BitWriter writer(stream);
                        for (uint32_t t = 0; t < triangleCount; ++t)
                        {
                            uint32_t i0 = meshlet.triangleIndices[t * 3 + 0];
                            uint32_t i1 = meshlet.triangleIndices[t * 3 + 1];
                            uint32_t i2 = meshlet.triangleIndices[t * 3 + 2];
                            if (i1 < std::min(i0, i2))
                            {
                                const uint32_t a = i0, b = i1, c = i2;
                                i0 = b; i1 = c; i2 = a;
                            }
                            else if (i2 < std::min(i0, i1))
                            {
                                const uint32_t a = i0, b = i1, c = i2;
                                i0 = c; i1 = a; i2 = b;
                            }
                            const uint32_t delta0 = i1 - i0;
                            const uint32_t delta1 = i2 - i0;
                            assert(delta0 < (1u << vg::kIndexOffsetBits) && delta1 < (1u << vg::kIndexOffsetBits));
                            writer.put(i0 | (delta0 << info.bitsPerIndex) | (delta1 << (info.bitsPerIndex + vg::kIndexOffsetBits)),
                                info.bitsPerIndex + vg::kIndexOffsetBits * 2);
                        }
                        writer.flush(4);
                    }
                    assert(stream.size() == info.sizes.index);
                    std::memcpy(pageBytes.data() + indexCursor, stream.data(), stream.size());
                    indexCursor += static_cast<uint32_t>(stream.size());

                    stream.clear();
                    {
                        BitWriter writer(stream);
                        for (uint32_t v = 0; v < vertexCount; ++v)
                        {
                            writer.put(info.quantizedPositions[v * 3 + 0], info.positionBits[0]);
                            writer.put(info.quantizedPositions[v * 3 + 1], info.positionBits[1]);
                            writer.put(info.quantizedPositions[v * 3 + 2], info.positionBits[2]);
                        }
                        writer.flush(4);
                    }
                    assert(stream.size() == info.sizes.position);
                    std::memcpy(pageBytes.data() + positionCursor, stream.data(), stream.size());
                    positionCursor += static_cast<uint32_t>(stream.size());

                    stream.clear();
                    {
                        BitWriter writer(stream);
                        uint32_t previousTangentBits = 0;
                        for (uint32_t v = 0; v < vertexCount; ++v)
                        {
                            const uint32_t vertexId = meshlet.vertexIds[v];
                            const uint32_t packedNormal = packNormal(getVertexNormal(vertexId), info.normalPrecision);
                            writer.put(packedNormal, 2 * info.normalPrecision);

                            if (mEncoded.hasTangents)
                            {
                                const float4& tangent = mDag.vertices.tangents[vertexId];
                                uint32_t tangentBits = previousTangentBits;
                                const float3 tangentX(tangent);
                                if (glm::dot(tangentX, tangentX) > 1e-8f)
                                {
                                    const bool signBit = tangent.w < 0.0f;
                                    uint32_t angle;
                                    if (packTangentAngle(angle, glm::normalize(tangentX), unpackNormal(packedNormal, info.normalPrecision), info.tangentPrecision))
                                        tangentBits = (signBit ? (1u << info.tangentPrecision) : 0u) | angle;
                                }
                                writer.put(tangentBits, info.tangentPrecision + 1);
                                previousTangentBits = tangentBits;
                            }

                            if (info.colorMode == vg::kVertexColorModeVariable)
                            {
                                const float4& color = mDag.vertices.colors[vertexId];
                                uint32_t packedColor = 0;
                                uint32_t shift = 0;
                                for (uint32_t channel = 0; channel < 4; ++channel)
                                {
                                    const uint32_t value = static_cast<uint32_t>(std::clamp(
                                        static_cast<int32_t>(std::floor(std::clamp(color[channel], 0.0f, 1.0f) * 255.999f)), 0, 255));
                                    packedColor |= (value - static_cast<uint32_t>(info.colorMin[channel])) << shift;
                                    shift += info.colorBits[channel];
                                }
                                writer.put(packedColor, shift);
                            }

                            for (uint32_t texCoordIndex = 0; texCoordIndex < mEncoded.texCoordCount; ++texCoordIndex)
                            {
                                const std::vector<float2>& texCoords = mDag.vertices.texCoords[texCoordIndex];
                                const float2 uv = texCoords.empty() ? float2(0.0f) : texCoords[vertexId];
                                writer.put(encodeTexCoordFloat(uv.x, vg::kTexCoordMantissaBits) - info.texCoords[texCoordIndex].min[0], info.texCoords[texCoordIndex].bits[0]);
                                writer.put(encodeTexCoordFloat(uv.y, vg::kTexCoordMantissaBits) - info.texCoords[texCoordIndex].min[1], info.texCoords[texCoordIndex].bits[1]);
                            }
                        }
                        writer.flush(4);
                    }
                    assert(stream.size() == info.sizes.attribute);
                    std::memcpy(pageBytes.data() + attributeCursor, stream.data(), stream.size());
                    attributeCursor += static_cast<uint32_t>(stream.size());
                }

                for (uint32_t row = 0; row < sizeof(vg::MeshletHeader) / 16; ++row)
                {
                    for (uint32_t local = 0; local < meshletCount; ++local)
                    {
                        std::memcpy(
                            pageBytes.data() + meshletSectionOffset + (row * meshletCount + local) * 16,
                            reinterpret_cast<const uint8_t*>(&headers[local]) + row * 16, 16);
                    }
                }
            }

            void writePages(vg::PagedGeometry& out)
            {
                const uint32_t pageCount = static_cast<uint32_t>(mPages.size());
                std::vector<std::vector<uint8_t>> pageBytes(pageCount);
                parallelFor(pageCount, [&](size_t pageIndex)
                {
                    writePage(static_cast<uint32_t>(pageIndex), pageBytes[pageIndex]);
                });

                for (uint32_t pageIndex = 0; pageIndex < pageCount; ++pageIndex)
                {
                    std::vector<uint8_t>& target = isRootPage(pageIndex) ? out.rootData : out.streamingData;
                    const std::vector<uint8_t> fixupChunk = buildFixupChunk(mFixups[pageIndex], mPages[pageIndex].meshletCount);

                    vg::PageState& state = out.pageStates[pageIndex];
                    state.bulkOffset = static_cast<uint32_t>(target.size());
                    state.pageSize = static_cast<uint32_t>(pageBytes[pageIndex].size());
                    state.bulkSize = static_cast<uint32_t>(fixupChunk.size()) + state.pageSize;
                    state.maxHierarchyDepth = static_cast<uint8_t>(mPages[pageIndex].maxHierarchyDepth);
                    state.flags = 0;

                    target.insert(target.end(), fixupChunk.begin(), fixupChunk.end());
                    target.insert(target.end(), pageBytes[pageIndex].begin(), pageBytes[pageIndex].end());
                }
            }

            const MeshletDAG& mDag;
            const MeshletEncodeResult& mEncoded;
            uint32_t mMaxRootPages = 1;
            std::vector<Page> mPages;
            std::vector<Part> mParts;
            std::vector<uint32_t> mMeshletPage;
            std::vector<vg::PageRangeKey> mGroupRanges;
            std::vector<PageFixups> mFixups;
        };
    }

    bool buildVirtualGeometryPages(
        const MeshletDAG& dag, const MeshletEncodeResult& encoded, const PageBuildSettings& settings, vg::PagedGeometry& outPages)
    {
        outPages = vg::PagedGeometry{};
        PageBuilder builder(dag, encoded, settings);
        return builder.build(outPages);
    }
}
