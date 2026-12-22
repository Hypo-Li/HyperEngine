#include "ComponentVisualizers.h"

#include <Engine/Component/Camera/Camera.h>
#include <Engine/Component/Environment/Atmosphere.h>
#include <Engine/Component/Environment/SkyBackground.h>
#include <Engine/Component/Joint/FixedJoint.h>
#include <Engine/Component/Joint/HingeJoint.h>
#include <Engine/Component/Joint/SpringJoint.h>
#include <Engine/Component/Spline/Spline.h>
#include <Engine/Framework/Entity.h>

#include <Core/Math/Math.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace hyp::ed
{
    namespace
    {
        constexpr float kSplinePointSize = 6.0f;
        constexpr uint32_t kSplineCurveSubIndexFlag = 1u << 31;

        class SplineVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const Spline& spline = static_cast<const Spline&>(component);
                setRepresentative(slot, kVisualizationPriorityEnvironment, VisualizationIconType::Spline, false);

                const int32_t pointCount = spline.getPointCount();
                if (pointCount == 0)
                    return;

                double3 minCorner(std::numeric_limits<double>::max());
                double3 maxCorner(std::numeric_limits<double>::lowest());
                auto include = [&](const double3& position)
                {
                    minCorner = glm::min(minCorner, position);
                    maxCorner = glm::max(maxCorner, position);
                };

                for (int32_t i = 0; i < pointCount; ++i)
                {
                    VisualizationPoint point;
                    point.position = double3(spline.getPointPosition(i));
                    point.size = kSplinePointSize;
                    point.subIndex = static_cast<uint32_t>(i);
                    point.ignoreDepth = true;
                    slot.detailItems.points.push_back(point);
                    include(point.position);
                }

                const int32_t segmentCount = spline.isClosed() ? pointCount : pointCount - 1;
                const int32_t samplesPerSegment = spline.getBakeSamplesPerSegment();
                for (int32_t segment = 0; segment < segmentCount; ++segment)
                {
                    double3 previous = double3(spline.getPositionAtKey(static_cast<float>(segment)));
                    for (int32_t sample = 1; sample <= samplesPerSegment; ++sample)
                    {
                        const float key = static_cast<float>(segment) + static_cast<float>(sample) / static_cast<float>(samplesPerSegment);
                        VisualizationLine line;
                        line.start = previous;
                        line.end = double3(spline.getPositionAtKey(key));
                        line.subIndex = kSplineCurveSubIndexFlag | static_cast<uint32_t>(segment);
                        slot.detailItems.lines.push_back(line);
                        include(line.end);
                        previous = line.end;
                    }
                }
                slot.bounds = Sphered((minCorner + maxCorner) * 0.5, Math::length(maxCorner - minCorner) * 0.5);
            }
        };

        constexpr double kJointGizmoSize = 0.5;
        constexpr double kJointArcStepDegrees = 5.0;
        constexpr double kJointLinkMinDistance = 1e-6;
        constexpr float kJointAnchorPointSize = 6.0f;
        constexpr uint32_t kJointAnchorSubIndex = 0;
        constexpr uint32_t kJointConnectedAnchorSubIndex = 1;
        constexpr uint32_t kJointLinkSubIndex = 2;
        constexpr uint32_t kJointAxisSubIndex = 3;
        constexpr uint32_t kJointLimitsSubIndex = 4;

        const float4 kJointAnchorColor(1.0f, 0.75f, 0.2f, 1.0f);
        const float4 kJointConnectedAnchorColor(0.3f, 0.85f, 1.0f, 1.0f);
        const float4 kJointLinkColor(1.0f, 1.0f, 1.0f, 0.6f);
        const float4 kJointAxisColor(0.95f, 0.3f, 0.3f, 1.0f);
        const float4 kJointLimitsColor(0.3f, 0.9f, 0.4f, 1.0f);
        constexpr uint32_t kJointMinDistanceSubIndex = 3;
        constexpr uint32_t kJointMaxDistanceSubIndex = 4;
        const float4 kJointMinDistanceColor(0.4f, 0.6f, 1.0f, 1.0f);
        const float4 kJointMaxDistanceColor(1.0f, 0.55f, 0.2f, 1.0f);

        double3 anchorWorldPosition(const Collider& collider, const float3& anchor)
        {
            const Transform& transform = collider.getEntity()->getTransform();
            return collider.getWorldCenter() + double3(transform.getWorldRotation() * (transform.getWorldScale() * anchor));
        }

        double3 connectedAnchorWorldPosition(const Joint& joint, const float3& connectedAnchor)
        {
            const Collider* connectedCollider = joint.getConnectedCollider();
            return connectedCollider ? anchorWorldPosition(*connectedCollider, connectedAnchor) : double3(connectedAnchor);
        }

        class JointGizmo
        {
        public:
            JointGizmo(const Component& component, VisualizationSlot& slot) :
                mSlot(slot),
                mWorldToLocal(glm::inverse(component.getEntity()->getTransform().getWorldMatrix()))
            {
            }

            void addPoint(const double3& world, const float4& color, uint32_t subIndex)
            {
                VisualizationPoint point;
                point.position = toLocal(world);
                point.size = kJointAnchorPointSize;
                point.color = color;
                point.subIndex = subIndex;
                point.ignoreDepth = true;
                mSlot.detailItems.points.push_back(point);
            }

            void addLine(const double3& start, const double3& end, const float4& color, uint32_t subIndex)
            {
                VisualizationLine line;
                line.start = toLocal(start);
                line.end = toLocal(end);
                line.color = color;
                line.subIndex = subIndex;
                line.ignoreDepth = true;
                mSlot.detailItems.lines.push_back(line);
            }

            void addAnchorPair(const double3& anchor, const double3& connectedAnchor)
            {
                addPoint(anchor, kJointAnchorColor, kJointAnchorSubIndex);
                addPoint(connectedAnchor, kJointConnectedAnchorColor, kJointConnectedAnchorSubIndex);
                if (glm::distance(anchor, connectedAnchor) > kJointLinkMinDistance)
                    addLine(anchor, connectedAnchor, kJointLinkColor, kJointLinkSubIndex);
            }

            void finish()
            {
                mSlot.bounds = Sphered((mMinCorner + mMaxCorner) * 0.5, Math::length(mMaxCorner - mMinCorner) * 0.5);
            }

        private:
            double3 toLocal(const double3& world)
            {
                const double3 local = double3(mWorldToLocal * double4(world, 1.0));
                mMinCorner = glm::min(mMinCorner, local);
                mMaxCorner = glm::max(mMaxCorner, local);
                return local;
            }

            VisualizationSlot& mSlot;
            double4x4 mWorldToLocal;
            double3 mMinCorner{ std::numeric_limits<double>::max() };
            double3 mMaxCorner{ std::numeric_limits<double>::lowest() };
        };

        // 与 Jolt 的 Vec3::GetNormalizedPerpendicular 一致, 铰链角度的零参考方向由它决定
        float3 hingeNormalAxis(const float3& axis)
        {
            if (std::abs(axis.x) > std::abs(axis.y))
                return float3(axis.z, 0.0f, -axis.x) / std::sqrt(axis.x * axis.x + axis.z * axis.z);
            return float3(0.0f, axis.z, -axis.y) / std::sqrt(axis.y * axis.y + axis.z * axis.z);
        }

        class HingeJointVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const HingeJoint& joint = static_cast<const HingeJoint&>(component);
                setRepresentative(slot, kVisualizationPriorityJoint, VisualizationIconType::Joint, false);

                const Collider* collider = joint.getCollider();
                if (!collider)
                    return;

                const Quaternion colliderRotation = collider->getEntity()->getTransform().getWorldRotation();
                const double3 anchor = anchorWorldPosition(*collider, joint.getAnchor());

                JointGizmo gizmo(component, slot);
                gizmo.addAnchorPair(anchor, connectedAnchorWorldPosition(joint, joint.getConnectedAnchor()));

                const float3 axis = joint.getAxis();
                if (glm::length(axis) > 0.0f)
                {
                    const double3 axisWorld = double3(glm::normalize(colliderRotation * axis));
                    gizmo.addLine(anchor - axisWorld * kJointGizmoSize, anchor + axisWorld * kJointGizmoSize, kJointAxisColor, kJointAxisSubIndex);

                    if (joint.getMinAngle() > -180.0f || joint.getMaxAngle() < 180.0f)
                    {
                        const double3 referenceWorld = double3(glm::normalize(colliderRotation * hingeNormalAxis(axis)));
                        const double3 tangentWorld = glm::cross(axisWorld, referenceWorld);
                        const double minAngle = joint.getMinAngle();
                        const double maxAngle = joint.getMaxAngle();
                        const int32_t steps = std::max(1, static_cast<int32_t>(std::ceil((maxAngle - minAngle) / kJointArcStepDegrees)));
                        auto arcPoint = [&](double degrees)
                        {
                            const double radians = glm::radians(degrees);
                            return anchor + (referenceWorld * std::cos(radians) + tangentWorld * std::sin(radians)) * kJointGizmoSize;
                        };

                        double3 previous = arcPoint(minAngle);
                        gizmo.addLine(anchor, previous, kJointLimitsColor, kJointLimitsSubIndex);
                        for (int32_t step = 1; step <= steps; ++step)
                        {
                            const double3 current = arcPoint(minAngle + (maxAngle - minAngle) * step / steps);
                            gizmo.addLine(previous, current, kJointLimitsColor, kJointLimitsSubIndex);
                            previous = current;
                        }
                        gizmo.addLine(previous, anchor, kJointLimitsColor, kJointLimitsSubIndex);
                    }
                }

                gizmo.finish();
            }
        };

        class FixedJointVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const FixedJoint& joint = static_cast<const FixedJoint&>(component);
                setRepresentative(slot, kVisualizationPriorityJoint, VisualizationIconType::Joint, false);

                const Collider* collider = joint.getCollider();
                const Collider* connectedCollider = joint.getConnectedCollider();
                if (!collider || !connectedCollider)
                    return;

                JointGizmo gizmo(component, slot);
                gizmo.addAnchorPair(collider->getWorldCenter(), connectedCollider->getWorldCenter());
                gizmo.finish();
            }
        };

        class SpringJointVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const SpringJoint& joint = static_cast<const SpringJoint&>(component);
                setRepresentative(slot, kVisualizationPriorityJoint, VisualizationIconType::Joint, false);

                const Collider* collider = joint.getCollider();
                if (!collider)
                    return;

                const double3 anchor = anchorWorldPosition(*collider, joint.getAnchor());
                const double3 connectedAnchor = connectedAnchorWorldPosition(joint, joint.getConnectedAnchor());

                JointGizmo gizmo(component, slot);
                gizmo.addAnchorPair(anchor, connectedAnchor);

                const double distance = glm::distance(anchor, connectedAnchor);
                if (distance > kJointLinkMinDistance)
                {
                    const double3 direction = (connectedAnchor - anchor) / distance;
                    if (joint.getMinDistance() > 0.0f)
                        gizmo.addPoint(anchor + direction * static_cast<double>(joint.getMinDistance()), kJointMinDistanceColor, kJointMinDistanceSubIndex);
                    if (joint.getMaxDistance() > 0.0f)
                        gizmo.addPoint(anchor + direction * static_cast<double>(joint.getMaxDistance()), kJointMaxDistanceColor, kJointMaxDistanceSubIndex);
                }

                gizmo.finish();
            }
        };

        using CameraVisualizer = IconVisualizer<kVisualizationPriorityCamera, VisualizationIconType::Camera>;
        using EnvironmentVisualizer = IconVisualizer<kVisualizationPriorityEnvironment, VisualizationIconType::Environment>;

        ComponentVisualizerRegistrar<Camera, CameraVisualizer> gCameraVisualizer;
        ComponentVisualizerRegistrar<Atmosphere, EnvironmentVisualizer> gAtmosphereVisualizer;
        ComponentVisualizerRegistrar<SkyBackground, EnvironmentVisualizer> gSkyBackgroundVisualizer;
        ComponentVisualizerRegistrar<HingeJoint, HingeJointVisualizer> gHingeJointVisualizer;
        ComponentVisualizerRegistrar<FixedJoint, FixedJointVisualizer> gFixedJointVisualizer;
        ComponentVisualizerRegistrar<SpringJoint, SpringJointVisualizer> gSpringJointVisualizer;
        ComponentVisualizerRegistrar<Spline, SplineVisualizer> gSplineVisualizer;
    }
}
