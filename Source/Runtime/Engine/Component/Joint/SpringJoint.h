#pragma once
#include <Core/Common/Api.h>
#include "Joint.h"

namespace hyp
{
    // 对应 JPH::DistanceConstraint——两个锚点之间的距离被限制在 [最小, 最大] 之内, 转动完全自由。
    class HYP_API SpringJoint : public Joint
    {
        REFLECT_CLASS(SpringJoint)
    public:
        float3 getAnchor() const noexcept
        {
            return mAnchor;
        }

        void setAnchor(float3 anchor) noexcept
        {
            mAnchor = anchor;
        }

        float3 getConnectedAnchor() const noexcept
        {
            return mConnectedAnchor;
        }

        void setConnectedAnchor(float3 anchor) noexcept
        {
            mConnectedAnchor = anchor;
        }

        // 负数 = 用创建约束时两个锚点的实际距离。
        float getMinDistance() const noexcept
        {
            return mMinDistance;
        }

        void setMinDistance(float distance) noexcept
        {
            mMinDistance = distance;
        }

        // 负数 = 用创建约束时两个锚点的实际距离。
        float getMaxDistance() const noexcept
        {
            return mMaxDistance;
        }

        void setMaxDistance(float distance) noexcept
        {
            mMaxDistance = distance;
        }

        // 单位 Hz, <= 0 = 不当弹簧用, 距离限制是硬限位。
        float getSpringFrequency() const noexcept
        {
            return mSpringFrequency;
        }

        void setSpringFrequency(float frequency) noexcept
        {
            mSpringFrequency = frequency;
        }

        float getSpringDamping() const noexcept
        {
            return mSpringDamping;
        }

        void setSpringDamping(float damping) noexcept
        {
            mSpringDamping = damping;
        }

    protected:
        ConstraintDesc getConstraintDesc() const override;

    private:
        float3 mAnchor = float3(0.0f);
        float3 mConnectedAnchor = float3(0.0f);
        float mMinDistance = -1.0f;
        float mMaxDistance = -1.0f;
        float mSpringFrequency = 0.0f;
        float mSpringDamping = 0.0f;
    };

    template <> HYP_API Type* Reflection::createType<SpringJoint>();
}
