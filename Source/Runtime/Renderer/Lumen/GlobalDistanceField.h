#pragma once
#include <Core/Common/RefCounted.h>
#include <Core/Math/Box.h>
#include <Core/Math/Vector.h>
#include <Renderer/RendererDefines.h>
#include <RenderBase/RenderBaseDefines.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace hyp
{
    class RenderBackend;

    inline constexpr int32_t kGlobalDistanceFieldCascadeCount = 4;
    inline constexpr int32_t kGlobalDistanceFieldBricksPerAxis = 36;
    inline constexpr int32_t kGlobalDistanceFieldCellsPerCascade =
        kGlobalDistanceFieldBricksPerAxis * kGlobalDistanceFieldBricksPerAxis * kGlobalDistanceFieldBricksPerAxis;

    inline constexpr int32_t kGlobalDistanceFieldInfluenceRangeInVoxels = 4;
    inline constexpr float kGlobalDistanceFieldInnermostHalfExtent = 25.0f;

    inline constexpr uint32_t kGlobalDistanceFieldCullGridFactor = 4;
    inline constexpr uint32_t kGlobalDistanceFieldCullGridResolution = kGlobalDistanceFieldBricksPerAxis / kGlobalDistanceFieldCullGridFactor;
    inline constexpr uint32_t kGlobalDistanceFieldCullTilesPerCascade =
        kGlobalDistanceFieldCullGridResolution * kGlobalDistanceFieldCullGridResolution * kGlobalDistanceFieldCullGridResolution;
    inline constexpr uint32_t kGlobalDistanceFieldCullGridAverageObjectsPerTile = 64;

    // 页表区间: [0, 8) 是静态层/合并后的动态层(查询端读), [8, 12) 是动态层自己持有的页
    inline constexpr uint32_t kGlobalDistanceFieldLayerCount = kGlobalDistanceFieldCascadeCount * 3;

    // 页表区间后面紧跟每级 cascade 的状态表: tile.xyz, offset.xyz(asfloat), scrollCells.xyz, 3 个保留字
    inline constexpr uint32_t kGlobalDistanceFieldCascadeStateWordCount = 12;
    inline constexpr uint32_t kGlobalDistanceFieldCascadeStateOffset =
        kGlobalDistanceFieldLayerCount * static_cast<uint32_t>(kGlobalDistanceFieldCellsPerCascade);
    inline constexpr uint32_t kGlobalDistanceFieldStateWordCount =
        kGlobalDistanceFieldCascadeStateOffset + kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldCascadeStateWordCount;

    // 每帧上传进 sIndices 的更新请求布局, 跟 GlobalDistanceFieldState.slang 必须保持一致
    inline constexpr uint32_t kGlobalDistanceFieldMaxUpdateBounds = 128;
    inline constexpr uint32_t kGlobalDistanceFieldUpdateBoundsWordCount = 8;
    inline constexpr uint32_t kGlobalDistanceFieldUpdateRequestCountOffset =
        kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldCascadeStateWordCount;
    inline constexpr uint32_t kGlobalDistanceFieldUpdateRequestBoundsOffset =
        kGlobalDistanceFieldUpdateRequestCountOffset + 2 * kGlobalDistanceFieldCascadeCount;
    inline constexpr uint32_t kGlobalDistanceFieldUpdateRequestWordCount =
        kGlobalDistanceFieldUpdateRequestBoundsOffset
        + 2 * kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldMaxUpdateBounds * kGlobalDistanceFieldUpdateBoundsWordCount;

    inline constexpr uint32_t kGlobalDistanceFieldObjectGridCellsPerBrickAxis = 4;
    inline constexpr uint32_t kGlobalDistanceFieldObjectGridCellsPerBrick =
        kGlobalDistanceFieldObjectGridCellsPerBrickAxis * kGlobalDistanceFieldObjectGridCellsPerBrickAxis * kGlobalDistanceFieldObjectGridCellsPerBrickAxis;
    inline constexpr uint32_t kGlobalDistanceFieldObjectGridCellCapacity = 4;
    inline constexpr uint32_t kGlobalDistanceFieldObjectGridWordsPerBrick = kGlobalDistanceFieldObjectGridCellsPerBrick * kGlobalDistanceFieldObjectGridCellCapacity;
    inline constexpr float kGlobalDistanceFieldObjectGridCardInterpolationRangeInVoxels = 3.0f;

    inline constexpr uint32_t kGlobalDistanceFieldInvalidCardRangeSlotBase = 0xFFFFFFFFu;

    class GlobalDistanceField
    {
    public:
        enum Layer : uint32_t
        {
            Layer_Static = 0,
            Layer_Dynamic = 1,
            Layer_Count = 2,
        };

        struct Cascade
        {
            double3 center{};
            float halfExtent = 0.0f;
            std::array<int64_t, 3> centerCell{};
            bool initialized = false;
            std::array<bool, Layer_Count> pendingFullUpdate{ true, true };
            std::array<std::vector<Boxd>, Layer_Count> modifiedBounds;
        };

        using Cascades = std::array<Cascade, kGlobalDistanceFieldCascadeCount>;

        struct UpdatePlan
        {
            std::vector<uint32_t> requestWords;
        };

        explicit GlobalDistanceField(RenderBackend& renderBackend) noexcept;

        ~GlobalDistanceField() noexcept;

        GlobalDistanceField(const GlobalDistanceField&) = delete;
        GlobalDistanceField& operator=(const GlobalDistanceField&) = delete;

        const Cascades& getCascades() const noexcept
        {
            return mCascades;
        }

        void markModified(const Boxd& worldBounds, Mobility mobility) noexcept;

        void markAllDirty() noexcept;

        // 提交这一帧的 cascade 重定心与更新区域; 只有确定会添加 GPU 更新 pass 时才能调用
        UpdatePlan beginUpdate(const double3& cameraWorldPosition);

        void ensureBuffers(uint32_t atlasSlotCapacity);

        bool consumeTableInit() noexcept
        {
            const bool needsInit = mTablesNeedInit;
            mTablesNeedInit = false;
            return needsInit;
        }

        rhi::Buffer* getIndirectionBuffer() const noexcept
        {
            return mIndirectionBuffer.get();
        }

        rhi::Buffer* getObjectGridBuffer() const noexcept
        {
            return mObjectGridBuffer.get();
        }

        static double getCellSize(float halfExtent) noexcept
        {
            return static_cast<double>(2.0f * halfExtent) / kGlobalDistanceFieldBricksPerAxis;
        }

    private:
        RenderBackend& mRenderBackend;
        Cascades mCascades;

        bool mTablesNeedInit = true;

        TRefCountPtr<rhi::Buffer> mIndirectionBuffer;
        TRefCountPtr<rhi::Buffer> mObjectGridBuffer;
    };
}
