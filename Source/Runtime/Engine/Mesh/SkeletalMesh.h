#pragma once
#include <Core/Common/Api.h>
#include "Mesh.h"
#include "../Skeleton/Skeleton.h"

namespace hyp
{
    // 不带 DistanceFieldData/CardData/MeshShapeProxy: 那些数据假设形状固定不变, 对姿势会变化的
    // 骨架网格不成立
    class HYP_API SkeletalMesh : public Mesh
    {
        REFLECT_CLASS(SkeletalMesh)
    public:
        SkeletalMesh() = default;

        Skeleton* getSkeleton() const noexcept
        {
            return mSkeleton;
        }

        void setSkeleton(Skeleton* skeleton) noexcept
        {
            mSkeleton = skeleton;
        }

    private:
        Skeleton* mSkeleton = nullptr;
    };

    template <> HYP_API Type* Reflection::createType<SkeletalMesh>();
}
