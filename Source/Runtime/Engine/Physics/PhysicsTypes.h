#pragma once
#include <Core/Common/Api.h>
#include "PhysicsHandle.h"
#include "PhysicsShapeDesc.h"
#include "PhysicsConstraintDesc.h"
#include "CompoundCollision.h"

#include <Core/Common/Guid.h>
#include <Core/Math/Vector.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <variant>
#include <vector>

namespace hyp
{
    enum class MotionType
    {
        Static,
        Dynamic,
        Kinematic
    };

    template <> HYP_API Type* Reflection::createType<MotionType>();

    // compoundCollision 为空是合法状态, CompoundCollider::onRegister() 会直接跳过建 Body。
    struct CompoundShapeDesc
    {
        CompoundCollision* compoundCollision = nullptr;
    };

    using ShapeDesc = std::variant<BoxShapeDesc, SphereShapeDesc, CapsuleShapeDesc, ConvexHullShapeDesc, CylinderShapeDesc, PlaneShapeDesc, MeshShapeDesc, CompoundShapeDesc>;

    // 球和复合碰撞体三轴取最大值; 胶囊和圆柱径向(XY)取最大值、轴向(Z)单独缩放, 其余形状原样返回
    inline float3 constrainShapeScale(const ShapeDesc& desc, float3 scale) noexcept
    {
        const float3 absScale(std::abs(scale.x), std::abs(scale.y), std::abs(scale.z));
        if (std::holds_alternative<SphereShapeDesc>(desc) || std::holds_alternative<CompoundShapeDesc>(desc))
            return float3(std::max({ absScale.x, absScale.y, absScale.z }));
        if (std::holds_alternative<CapsuleShapeDesc>(desc) || std::holds_alternative<CylinderShapeDesc>(desc))
        {
            const float radial = std::max(absScale.x, absScale.y);
            return float3(radial, radial, absScale.z);
        }
        return scale;
    }

    // SwingTwist/SixDOF 还没展开字段, 等对应的 Joint 组件要实现时再加进这个 variant。
    using ConstraintDesc = std::variant<HingeConstraintDesc, FixedConstraintDesc, SpringConstraintDesc, PointConstraintDesc>;

    using PhysicsBodyHandle = TPhysicsHandle<PhysicsResourceType::Body>;
    using PhysicsConstraintHandle = TPhysicsHandle<PhysicsResourceType::Constraint>;

    struct PhysicsOverlapEvent
    {
        Guid trigger;
        Guid other;
        bool begin = true;
    };

    enum class PhysicsRadialFalloff : uint8_t
    {
        Constant,
        Linear,
    };

    struct PhysicsQueryParams
    {
        uint32_t layerMask = ~0u;
        bool includeTriggers = false;
        std::vector<PhysicsBodyHandle> ignoredBodies;
    };

    struct PhysicsRaycastHit
    {
        Guid owner;
        double3 position = double3(0.0);
        float3 normal = float3(0.0f);
        float distance = 0.0f;
    };
}
