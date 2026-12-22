#pragma once
#include <Core/Common/Guid.h>
#include <Jolt/Jolt.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <functional>
#include <memory>
#include <unordered_map>

namespace hyp
{
    struct PhysicsSystemImpl
    {
        struct MeshShapeCacheKey
        {
            Guid meshGuid;
            uint32_t lodLevel = 0;
            bool operator==(const MeshShapeCacheKey&) const noexcept = default;
        };
        struct MeshShapeCacheKeyHash
        {
            size_t operator()(const MeshShapeCacheKey& key) const noexcept
            {
                return std::hash<Guid>()(key.meshGuid) ^ (std::hash<uint32_t>()(key.lodLevel) << 1);
            }
        };
        JPH::RefConst<JPH::Shape> getOrBuildMeshShape(Guid meshGuid, uint32_t lodLevel, const std::function<JPH::RefConst<JPH::Shape>()>& buildFn);
        std::unique_ptr<JPH::TempAllocatorImpl> mTempAllocator;
        std::unique_ptr<JPH::JobSystemThreadPool> mJobSystem;
        std::unordered_map<MeshShapeCacheKey, JPH::RefConst<JPH::Shape>, MeshShapeCacheKeyHash> mMeshShapeCache;
    };
}
