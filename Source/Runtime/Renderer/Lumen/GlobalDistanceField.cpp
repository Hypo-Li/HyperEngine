#include <Renderer/Lumen/GlobalDistanceField.h>

#include <RenderBase/GpuResource/DistanceFieldBrickAtlas.h>
#include <RenderBase/RenderBackend.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

namespace hyp
{
    namespace
    {
        constexpr int64_t kHalfBricks = kGlobalDistanceFieldBricksPerAxis / 2;

        struct UpdateRegion
        {
            float3 center;
            float3 extent;
            bool expandByInfluence;
        };

        double distanceSquaredBetweenBoxes(const double3& centerA, const double3& extentA, const double3& centerB, const double3& extentB)
        {
            double sum = 0.0;
            for (int i = 0; i < 3; ++i)
            {
                const double separation = std::max(std::abs(centerA[i] - centerB[i]) - (extentA[i] + extentB[i]), 0.0);
                sum += separation * separation;
            }
            return sum;
        }

        double getInfluenceRadius(double cellSize)
        {
            return kGlobalDistanceFieldInfluenceRangeInVoxels * (cellSize / kDistanceFieldUniqueBrickSize);
        }

        void writeRegion(uint32_t* requestWords, uint32_t layer, int32_t cascadeIndex, uint32_t regionIndex, const UpdateRegion& region)
        {
            const uint32_t block = layer * kGlobalDistanceFieldCascadeCount + static_cast<uint32_t>(cascadeIndex);
            uint32_t* dst = requestWords + kGlobalDistanceFieldUpdateRequestBoundsOffset
                + (block * kGlobalDistanceFieldMaxUpdateBounds + regionIndex) * kGlobalDistanceFieldUpdateBoundsWordCount;
            dst[0] = std::bit_cast<uint32_t>(region.center.x);
            dst[1] = std::bit_cast<uint32_t>(region.center.y);
            dst[2] = std::bit_cast<uint32_t>(region.center.z);
            dst[3] = std::bit_cast<uint32_t>(region.expandByInfluence ? 1.0f : 0.0f);
            dst[4] = std::bit_cast<uint32_t>(region.extent.x);
            dst[5] = std::bit_cast<uint32_t>(region.extent.y);
            dst[6] = std::bit_cast<uint32_t>(region.extent.z);
            dst[7] = 0u;
        }
    }

    GlobalDistanceField::GlobalDistanceField(RenderBackend& renderBackend) noexcept :
        mRenderBackend(renderBackend)
    {
        for (int32_t i = 0; i < kGlobalDistanceFieldCascadeCount; ++i)
            mCascades[i].halfExtent = kGlobalDistanceFieldInnermostHalfExtent * static_cast<float>(1 << i);
    }

    GlobalDistanceField::~GlobalDistanceField() noexcept
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [indirectionBuffer = std::move(mIndirectionBuffer),
            objectGridBuffer = std::move(mObjectGridBuffer)]() mutable
            {
                indirectionBuffer = nullptr;
                objectGridBuffer = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    void GlobalDistanceField::markModified(const Boxd& worldBounds, Mobility mobility) noexcept
    {
        const Layer layer = mobility == Mobility::Static ? Layer_Static : Layer_Dynamic;
        const double3 boundsCenter = worldBounds.getCenter();
        const double3 boundsExtent = worldBounds.getExtent();

        for (Cascade& cascade : mCascades)
        {
            if (!cascade.initialized)
                continue;

            const double cellSize = getCellSize(cascade.halfExtent);
            const double influence = getInfluenceRadius(cellSize);
            const double3 cascadeExtent(static_cast<double>(cascade.halfExtent));
            if (distanceSquaredBetweenBoxes(cascade.center, cascadeExtent, boundsCenter, boundsExtent) >= influence * influence)
                continue;

            std::vector<Boxd>& list = cascade.modifiedBounds[layer];
            list.push_back(worldBounds);
            if (list.size() > kGlobalDistanceFieldMaxUpdateBounds)
            {
                list.clear();
                cascade.pendingFullUpdate[Layer_Dynamic] = true;
                if (layer == Layer_Static)
                    cascade.pendingFullUpdate[Layer_Static] = true;
            }
        }
    }

    void GlobalDistanceField::markAllDirty() noexcept
    {
        for (Cascade& cascade : mCascades)
            cascade.pendingFullUpdate = { true, true };
    }

    GlobalDistanceField::UpdatePlan GlobalDistanceField::beginUpdate(const double3& cameraWorldPosition)
    {
        UpdatePlan plan;
        plan.requestWords.assign(kGlobalDistanceFieldUpdateRequestWordCount, 0u);
        uint32_t* requestWords = plan.requestWords.data();

        for (int32_t cascadeIndex = 0; cascadeIndex < kGlobalDistanceFieldCascadeCount; ++cascadeIndex)
        {
            Cascade& cascade = mCascades[cascadeIndex];
            const double cellSize = getCellSize(cascade.halfExtent);
            const double influence = getInfluenceRadius(cellSize);

            std::array<int64_t, 3> newCell{};
            std::array<int64_t, 3> movement{};
            bool movedTooFar = !cascade.initialized;
            for (int axis = 0; axis < 3; ++axis)
            {
                newCell[axis] = static_cast<int64_t>(std::llround(cameraWorldPosition[axis] / cellSize));
                movement[axis] = cascade.initialized ? newCell[axis] - cascade.centerCell[axis] : 0;
                if (std::abs(movement[axis]) >= kGlobalDistanceFieldBricksPerAxis)
                    movedTooFar = true;
            }

            const double3 newCenter(
                static_cast<double>(newCell[0]) * cellSize,
                static_cast<double>(newCell[1]) * cellSize,
                static_cast<double>(newCell[2]) * cellSize);

            WorldCoord centerCoord;
            centerCoord.fromDouble3(newCenter);
            uint32_t* stateWords = requestWords + cascadeIndex * kGlobalDistanceFieldCascadeStateWordCount;
            for (int axis = 0; axis < 3; ++axis)
            {
                stateWords[axis] = std::bit_cast<uint32_t>(centerCoord.tile[axis]);
                stateWords[3 + axis] = std::bit_cast<uint32_t>(centerCoord.offset[axis]);
                const int64_t scroll = ((newCell[axis] - kHalfBricks) % kGlobalDistanceFieldBricksPerAxis + kGlobalDistanceFieldBricksPerAxis) % kGlobalDistanceFieldBricksPerAxis;
                stateWords[6 + axis] = static_cast<uint32_t>(scroll);
            }

            const float cellSizeF = static_cast<float>(cellSize);
            const double3 cascadeExtent(static_cast<double>(cascade.halfExtent));

            const auto relativeRegion = [&](const Boxd& worldBounds, bool& valid)
                {
                    const double3 boundsCenter = worldBounds.getCenter();
                    const double3 boundsExtent = worldBounds.getExtent();
                    valid = distanceSquaredBetweenBoxes(newCenter, cascadeExtent, boundsCenter, boundsExtent) < influence * influence;
                    return UpdateRegion{ float3(boundsCenter - newCenter), float3(boundsExtent), true };
                };

            for (uint32_t layer = 0; layer < Layer_Count; ++layer)
            {
                std::vector<UpdateRegion> regions;
                bool fullUpdate = movedTooFar || cascade.pendingFullUpdate[layer];

                if (!fullUpdate)
                {
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        if (movement[axis] == 0)
                            continue;

                        float3 low(-static_cast<float>(kHalfBricks));
                        float3 high(static_cast<float>(kHalfBricks));
                        if (movement[axis] > 0)
                            low[axis] = static_cast<float>(kHalfBricks - movement[axis]);
                        else
                            high[axis] = static_cast<float>(-kHalfBricks - movement[axis]);

                        const float3 center = (low + high) * 0.5f * cellSizeF;
                        const float3 extent = (high - low) * 0.5f * cellSizeF + float3(0.5f * cellSizeF);
                        regions.push_back({ center, extent, false });
                    }

                    for (const Boxd& modified : cascade.modifiedBounds[Layer_Static])
                    {
                        bool valid = false;
                        const UpdateRegion region = relativeRegion(modified, valid);
                        if (valid)
                            regions.push_back(region);
                    }
                    if (layer == Layer_Dynamic)
                    {
                        for (const Boxd& modified : cascade.modifiedBounds[Layer_Dynamic])
                        {
                            bool valid = false;
                            const UpdateRegion region = relativeRegion(modified, valid);
                            if (valid)
                                regions.push_back(region);
                        }
                    }

                    if (regions.size() > kGlobalDistanceFieldMaxUpdateBounds)
                        fullUpdate = true;
                }

                if (fullUpdate)
                {
                    regions.clear();
                    regions.push_back({ float3(0.0f), float3(cascade.halfExtent + cellSizeF), false });
                }

                requestWords[kGlobalDistanceFieldUpdateRequestCountOffset + layer * kGlobalDistanceFieldCascadeCount + cascadeIndex] =
                    static_cast<uint32_t>(regions.size());
                for (uint32_t i = 0; i < regions.size(); ++i)
                    writeRegion(requestWords, layer, cascadeIndex, i, regions[i]);
            }

            cascade.centerCell = newCell;
            cascade.center = newCenter;
            cascade.initialized = true;
            cascade.pendingFullUpdate = { false, false };
            for (std::vector<Boxd>& list : cascade.modifiedBounds)
                list.clear();
        }

        return plan;
    }

    void GlobalDistanceField::ensureBuffers(uint32_t atlasSlotCapacity)
    {
        if (!mIndirectionBuffer)
        {
            rhi::BufferDesc desc;
            desc.size = static_cast<uint64_t>(kGlobalDistanceFieldStateWordCount) * sizeof(uint32_t);
            desc.usage = rhi::BufferUsage::Storage;
            mIndirectionBuffer = mRenderBackend.getDevice().createBuffer(desc, rhi::MemoryType::Gpu_Only);
            mIndirectionBuffer->setDebugName("GlobalDistanceField.Indirection");
        }

        if (!mObjectGridBuffer)
        {
            rhi::BufferDesc desc;
            desc.size = static_cast<uint64_t>(atlasSlotCapacity) * kGlobalDistanceFieldObjectGridWordsPerBrick * sizeof(uint32_t);
            desc.usage = rhi::BufferUsage::Storage;
            mObjectGridBuffer = mRenderBackend.getDevice().createBuffer(desc, rhi::MemoryType::Gpu_Only);
            mObjectGridBuffer->setDebugName("GlobalDistanceField.ObjectGrid");
        }
    }
}
