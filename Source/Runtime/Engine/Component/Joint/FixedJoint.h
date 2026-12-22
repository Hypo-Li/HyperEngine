#pragma once
#include <Core/Common/Api.h>
#include "Joint.h"

namespace hyp
{
    // 对应 JPH::FixedConstraint——两个 Body 创建约束时刻的相对位姿被锁死, 没有可调参数。
    class HYP_API FixedJoint : public Joint
    {
        REFLECT_CLASS(FixedJoint)
    protected:
        ConstraintDesc getConstraintDesc() const override
        {
            return FixedConstraintDesc{};
        }
    };

    template <> HYP_API Type* Reflection::createType<FixedJoint>();
}
