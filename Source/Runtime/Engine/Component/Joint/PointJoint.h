#pragma once
#include <Core/Common/Api.h>
#include "Joint.h"

namespace hyp
{
    class HYP_API PointJoint : public Joint
    {
        REFLECT_CLASS(PointJoint)
    public:
        float3 getAnchor() const noexcept { return mAnchor; }
        void setAnchor(float3 anchor) noexcept { mAnchor = anchor; }
        float3 getConnectedAnchor() const noexcept { return mConnectedAnchor; }
        void setConnectedAnchor(float3 anchor) noexcept { mConnectedAnchor = anchor; }

    protected:
        ConstraintDesc getConstraintDesc() const override;

    private:
        float3 mAnchor = float3(0.0f);
        float3 mConnectedAnchor = float3(0.0f);
    };

    template <> HYP_API Type* Reflection::createType<PointJoint>();
}
