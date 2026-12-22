#pragma once
#include <Core/Common/Api.h>
#include "Collider.h"
#include "../../Mesh/StaticMesh.h"

#include <algorithm>

namespace hyp
{
    // 只能是 Static/Kinematic(Jolt 的 MeshShape::MustBeStatic())。
    class HYP_API MeshCollider : public Collider
    {
        REFLECT_CLASS(MeshCollider)
    public:
        MeshCollider();

        StaticMesh* getMesh() const noexcept
        {
            return mMesh;
        }

        void setMesh(StaticMesh* mesh) noexcept
        {
            mMesh = mesh;
            mLODLevel = clampLODLevel(mLODLevel);
        }

        void setLODLevel(uint32_t lodLevel) noexcept
        {
            mLODLevel = clampLODLevel(lodLevel);
        }

        uint32_t getLODLevel() const noexcept
        {
            return mLODLevel;
        }

        bool supportsDynamicMotion() const noexcept override
        {
            return false;
        }

        // mMesh 为空时跳过建 Body。
        void onRegister() override;

    protected:
        ShapeDesc getShapeDesc() const override
        {
            return MeshShapeDesc{ mMesh, mLODLevel };
        }

    private:
        uint32_t clampLODLevel(uint32_t lodLevel) const noexcept
        {
            const uint32_t lodCount = mMesh ? mMesh->getLODCount() : 0;
            return lodCount > 0 ? std::min(lodLevel, lodCount - 1) : 0;
        }

        StaticMesh* mMesh = nullptr;
        uint32_t mLODLevel = 0;
    };

    template <> HYP_API Type* Reflection::createType<MeshCollider>();
}
