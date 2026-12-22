#include "Gizmo.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>

namespace hyp::ed
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        constexpr double kShaftLength = 35.0;
        constexpr double kShaftRadius = 1.2;
        constexpr double kConeTipOffset = 12.0;
        constexpr double kConeScale = 13.0;
        constexpr double kConeHalfAngle = 5.0 * kPi * kPi / 180.0;
        constexpr double kScreenHandleRadius = 4.0;
        constexpr double kPlaneOffset = 12.5;
        constexpr double kPlaneSize = 10.0;
        constexpr float kPlaneAlpha = 0.35f;
        constexpr double kPlaneHideCosAngle = 0.052;

        constexpr double kScaleLengthOffset = 5.0;
        constexpr double kScaleCubeHeadOffset = 3.0;
        constexpr double kScaleCubeHalfExtent = 4.0;

        constexpr double kRotateInnerRadius = 48.0;
        constexpr double kRotateOuterRadius = 56.0;
        constexpr float kRotateFillAlpha = 0.15f;
        constexpr float kRotateFillHighlightAlpha = 63.0f / 255.0f;
        constexpr float kRotateBandAlpha = 0.6f;
        constexpr double kRotateBorderRatio = 0.02;

        constexpr double kPixelsPerUnit = 2.0;
        constexpr double kAxisHitTolerancePixels = 6.0;
        constexpr double kScreenHandleHitTolerancePixels = 2.0;
        constexpr double kScaleDeltaPerPixel = 0.01;
        constexpr double kPlaneHitToleranceUnits = 1.0;
        constexpr double kRingHitToleranceUnits = 1.5;

        constexpr double kModalMinPivotDistance = 8.0;
        constexpr size_t kModalMaxTextLength = 16;
        constexpr double kModalAxisLineLength = 1e5;
        constexpr double kModalAxisLineDistanceRatio = 1e4;
        constexpr float kModalAxisLineLift = 0.4f;
        constexpr double kModalPlaneMinCos = 0.05;

        constexpr double kAxisScreenRidge = 0.05;
        constexpr double kAxisVanishingFraction = 0.999;
        constexpr double kAxisNearDepthRatio = 0.05;
        constexpr double kConstraintRayGainLimit = 4.0;
        constexpr double kConstraintScreenRidge = 0.25;
        constexpr double kConstraintScreenOnlyConditioning = 0.15;
        constexpr double kConstraintRayOnlyConditioning = 0.4;
        constexpr double kOverlayNearW = 1e-3;

        constexpr uint32_t kHandleScreenBit = 8;
        constexpr uint32_t kHandleXYZMask = 7;
        // 垂直于 X、Y、Z 轴的平面分别由 YZ、XZ、XY 两根轴撑开
        constexpr uint32_t kPlaneMasks[3] = { 6, 5, 3 };

        const float4 kHighlightColor(1.0f, 1.0f, 0.0f, 1.0f);

        struct Axis
        {
            double3 direction;
            double3 tangent;
            double3 bitangent;
            float4 color;
        };

        struct Frame
        {
            double3 origin;
            double4x4 view;
            double3x3 viewRotation;
            double4x4 viewProjection;
            double3 cameraPosition;
            double projectionX;
            double projectionY;
            uint2 extent;
            double unit;
            double3 directionToOrigin;
            std::array<Axis, 3> axes;
            uint32_t highlight;
        };

        struct Ray
        {
            double3 origin;
            double3 direction;
        };

        struct HitCandidate
        {
            GizmoHandle handle;
            double depth;
        };

        std::array<Axis, 3> makeAxes(const double3x3& orientation)
        {
            return {
                Axis{ orientation * double3(1.0, 0.0, 0.0), orientation * double3(0.0, 1.0, 0.0), orientation * double3(0.0, 0.0, 1.0), float4(0.594f, 0.0197f, 0.0f, 1.0f) },
                Axis{ orientation * double3(0.0, 1.0, 0.0), orientation * double3(0.0, 0.0, 1.0), orientation * double3(1.0, 0.0, 0.0), float4(0.1349f, 0.3959f, 0.0f, 1.0f) },
                Axis{ orientation * double3(0.0, 0.0, 1.0), orientation * double3(1.0, 0.0, 0.0), orientation * double3(0.0, 1.0, 0.0), float4(0.0251f, 0.207f, 0.85f, 1.0f) }
            };
        }

        // 缩放照 UE 一律沿实体本地轴, 与选的空间无关
        GizmoSpace resolveSpace(GizmoSpace space, GizmoMode mode)
        {
            return mode == GizmoMode::Scale ? GizmoSpace::Local : space;
        }

        std::optional<Frame> makeFrame(const GizmoContext& context, GizmoSpace space, const GeoCoordSystem& geoCoordSystem, GizmoHandle highlighted, const std::array<double3, 3>* frozenAxes = nullptr)
        {
            if (context.viewportExtent.x == 0 || context.viewportExtent.y == 0)
                return std::nullopt;

            double depth = -(context.viewMatrix * double4(context.origin, 1.0)).z;
            if (depth <= 0.0)
                return std::nullopt;

            Frame frame;
            frame.origin = context.origin;
            frame.view = context.viewMatrix;
            frame.viewRotation = double3x3(context.viewMatrix);
            frame.cameraPosition = -(glm::transpose(frame.viewRotation) * double3(context.viewMatrix[3]));
            frame.viewProjection = double4x4(context.projectionMatrix) * context.viewMatrix;
            frame.projectionX = static_cast<double>(context.projectionMatrix[0][0]);
            frame.projectionY = static_cast<double>(context.projectionMatrix[1][1]);
            frame.extent = context.viewportExtent;
            // UE FSpaceDescriptor::UniformScale: 1 个 gizmo 单位约等于 2 个屏幕像素
            frame.unit = depth * 4.0 / (frame.projectionX * frame.extent.x);
            frame.directionToOrigin = glm::normalize(context.origin - frame.cameraPosition);
            if (frozenAxes)
                frame.axes = makeAxes(double3x3((*frozenAxes)[0], (*frozenAxes)[1], (*frozenAxes)[2]));
            else if (space == GizmoSpace::Globe)
                frame.axes = makeAxes(double3x3(glm::mat3_cast(glm::dquat(geoCoordSystem.makeEnuRotation(context.origin)))));
            else
                frame.axes = makeAxes(space == GizmoSpace::Local ? double3x3(glm::mat3_cast(glm::dquat(context.orientation))) : double3x3(1.0));
            frame.highlight = static_cast<uint32_t>(highlighted);
            return frame;
        }

        double4x4 makeWorldMatrix(const double3& tangent, const double3& bitangent, const double3& direction, const double3& translation)
        {
            double4x4 world(1.0);
            world[0] = double4(tangent, 0.0);
            world[1] = double4(bitangent, 0.0);
            world[2] = double4(direction, 0.0);
            world[3] = double4(translation, 1.0);
            return world;
        }

        double4x4 makeAxisMatrix(const Axis& axis, const double3& translation, double radius, double length)
        {
            return makeWorldMatrix(axis.tangent * radius, axis.bitangent * radius, axis.direction * length, translation);
        }

        GizmoSolid makeSolid(GizmoSolidShape shape, const Frame& frame, const double4x4& world, const float4& color, bool overlay = false)
        {
            GizmoSolid solid;
            solid.shape = shape;
            solid.objectToClip = float4x4(frame.viewProjection * world);
            solid.objectToView = float4x4(frame.view * world);
            solid.color = color;
            solid.overlay = overlay;
            solid.sortDepth = static_cast<float>((frame.viewProjection * world * double4(0.5, 0.5, 0.0, 1.0)).w);
            return solid;
        }

        float4 axisColor(const Frame& frame, int axisIndex)
        {
            return (frame.highlight & (1u << axisIndex)) != 0 ? kHighlightColor : frame.axes[axisIndex].color;
        }

        bool isPlaneHighlighted(const Frame& frame, int normalIndex)
        {
            return (frame.highlight & kPlaneMasks[normalIndex]) == kPlaneMasks[normalIndex];
        }

        bool isPlaneVisible(const Frame& frame, int normalIndex)
        {
            return std::abs(glm::dot(frame.axes[normalIndex].direction, frame.directionToOrigin)) >= kPlaneHideCosAngle;
        }

        struct RingAxes
        {
            double3 axis0;
            double3 axis1;
        };

        // 每根圆弧的 0 度轴和 90 度轴照 UE Render_Rotate 里 DrawRotationArc 的传参
        constexpr int kRingArcAxes[3][2] = { { 2, 1 }, { 0, 2 }, { 0, 1 } };

        RingAxes getRingAxes(const Frame& frame, int ringIndex)
        {
            double3 axis0 = frame.axes[kRingArcAxes[ringIndex][0]].direction;
            double3 axis1 = frame.axes[kRingArcAxes[ringIndex][1]].direction;
            return {
                glm::dot(axis0, frame.directionToOrigin) <= 0.0 ? axis0 : -axis0,
                glm::dot(axis1, frame.directionToOrigin) <= 0.0 ? axis1 : -axis1
            };
        }

        void appendPlaneHandles(std::vector<GizmoSolid>& solids, const Frame& frame)
        {
            for (int normalIndex = 0; normalIndex < 3; ++normalIndex)
            {
                if (!isPlaneVisible(frame, normalIndex))
                    continue;

                const Axis& tangentAxis = frame.axes[(normalIndex + 1) % 3];
                const Axis& bitangentAxis = frame.axes[(normalIndex + 2) % 3];

                double4x4 world(1.0);
                world[0] = double4(tangentAxis.direction * (frame.unit * kPlaneSize), 0.0);
                world[1] = double4(bitangentAxis.direction * (frame.unit * kPlaneSize), 0.0);
                world[3] = double4(frame.origin + (tangentAxis.direction + bitangentAxis.direction) * (frame.unit * kPlaneOffset), 1.0);

                const float4& color = isPlaneHighlighted(frame, normalIndex) ? kHighlightColor : frame.axes[normalIndex].color;
                solids.push_back(makeSolid(GizmoSolidShape::Quad, frame, world, float4(color.x, color.y, color.z, kPlaneAlpha), true));
            }
        }

        void appendTranslate(std::vector<GizmoSolid>& solids, const Frame& frame)
        {
            double coneLength = kConeScale * std::cos(kConeHalfAngle);
            double coneRadius = kConeScale * std::sin(kConeHalfAngle);
            double coneBaseOffset = kShaftLength + kConeTipOffset - coneLength;
            for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
            {
                const Axis& axis = frame.axes[axisIndex];
                float4 color = axisColor(frame, axisIndex);
                solids.push_back(makeSolid(GizmoSolidShape::Cylinder, frame, makeAxisMatrix(axis, frame.origin, frame.unit * kShaftRadius, frame.unit * kShaftLength), color));
                solids.push_back(makeSolid(GizmoSolidShape::Cone, frame, makeAxisMatrix(axis, frame.origin + axis.direction * (frame.unit * coneBaseOffset), frame.unit * coneRadius, frame.unit * coneLength), color));
            }

            appendPlaneHandles(solids, frame);

            double screenHandleRadius = frame.unit * kScreenHandleRadius;
            float4 screenHandleColor = (frame.highlight & kHandleScreenBit) != 0 ? kHighlightColor : float4(1.0f, 1.0f, 1.0f, 1.0f);
            solids.push_back(makeSolid(GizmoSolidShape::Sphere, frame, makeWorldMatrix(frame.axes[0].direction * screenHandleRadius, frame.axes[1].direction * screenHandleRadius, frame.axes[2].direction * screenHandleRadius, frame.origin), screenHandleColor));
        }

        // 圆环内外两条边上各一道不透明的细带, 对应 UE 在圆弧两条边上画的细线
        void appendArcBorders(std::vector<GizmoSolid>& solids, const Frame& frame, const double4x4& world, const float4& color, float2 range)
        {
            float innerRatio = static_cast<float>(kRotateInnerRadius / kRotateOuterRadius);
            float borderRatio = static_cast<float>(kRotateBorderRatio);
            for (float2 radius : { float2(1.0f - borderRatio, 1.0f), float2(innerRatio, innerRatio + borderRatio) })
            {
                GizmoSolid solid = makeSolid(GizmoSolidShape::ArcBand, frame, world, color, true);
                solid.arcRange = range;
                solid.arcRadius = radius;
                solids.push_back(solid);
            }
        }

        void appendRotate(std::vector<GizmoSolid>& solids, const Frame& frame)
        {
            for (int ringIndex = 0; ringIndex < 3; ++ringIndex)
            {
                RingAxes ring = getRingAxes(frame, ringIndex);
                double radius = frame.unit * kRotateOuterRadius;
                double4x4 world = makeWorldMatrix(ring.axis0 * radius, ring.axis1 * radius, glm::cross(ring.axis0, ring.axis1) * radius, frame.origin);

                bool highlighted = (frame.highlight & (1u << ringIndex)) != 0 && frame.highlight != kHandleXYZMask;
                const float4& color = highlighted ? kHighlightColor : frame.axes[ringIndex].color;
                solids.push_back(makeSolid(GizmoSolidShape::ArcBand, frame, world, float4(color.x, color.y, color.z, kRotateBandAlpha), true));
                solids.push_back(makeSolid(GizmoSolidShape::ArcFill, frame, world, float4(color.x, color.y, color.z, highlighted ? kRotateFillHighlightAlpha : kRotateFillAlpha), true));
                appendArcBorders(solids, frame, world, color, float2(0.0f, static_cast<float>(0.5 * kPi)));
            }
        }

        // 拖拽旋转时只画被拖的那根轴的整圈: 已转过的部分高亮, 剩下的几乎透明
        void appendRotateDrag(std::vector<GizmoSolid>& solids, const Frame& frame, int ringIndex, const double3& startOffset, double dragAngle)
        {
            double3 axis0 = frame.axes[kRingArcAxes[ringIndex][0]].direction;
            double3 axis1 = frame.axes[kRingArcAxes[ringIndex][1]].direction;
            double3 ringNormal = glm::cross(axis0, axis1);
            double handedness = glm::dot(ringNormal, frame.axes[ringIndex].direction) < 0.0 ? -1.0 : 1.0;
            double startAngle = std::atan2(glm::dot(startOffset, axis1), glm::dot(startOffset, axis0));
            double sweep = std::clamp(dragAngle * handedness, -2.0 * kPi, 2.0 * kPi);

            float2 filledRange = sweep >= 0.0 ? float2(startAngle, startAngle + sweep) : float2(startAngle + sweep, startAngle);
            float2 restRange = sweep >= 0.0 ? float2(startAngle + sweep, startAngle + 2.0 * kPi) : float2(startAngle, startAngle + sweep + 2.0 * kPi);

            double radius = frame.unit * kRotateOuterRadius;
            double4x4 world = makeWorldMatrix(axis0 * radius, axis1 * radius, ringNormal * radius, frame.origin);
            auto addArc = [&](GizmoSolidShape shape, float2 range, float alpha)
            {
                GizmoSolid solid = makeSolid(shape, frame, world, float4(kHighlightColor.x, kHighlightColor.y, kHighlightColor.z, alpha), true);
                solid.arcRange = range;
                solids.push_back(solid);
            };
            addArc(GizmoSolidShape::ArcBand, filledRange, kRotateBandAlpha);
            addArc(GizmoSolidShape::ArcBand, restRange, kRotateFillAlpha);
            addArc(GizmoSolidShape::ArcFill, float2(0.0f, static_cast<float>(2.0 * kPi)), kRotateFillAlpha);
            appendArcBorders(solids, frame, world, kHighlightColor, float2(0.0f, static_cast<float>(2.0 * kPi)));
        }

        void appendScale(std::vector<GizmoSolid>& solids, const Frame& frame)
        {
            double axisLength = kShaftLength - kScaleLengthOffset * 2.0;
            double cubeHeadOffset = axisLength + kScaleCubeHeadOffset + kScaleLengthOffset;
            for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
            {
                const Axis& axis = frame.axes[axisIndex];
                float4 color = axisColor(frame, axisIndex);
                solids.push_back(makeSolid(GizmoSolidShape::Cylinder, frame, makeAxisMatrix(axis, frame.origin + axis.direction * (frame.unit * kScaleLengthOffset), frame.unit * kShaftRadius, frame.unit * axisLength), color));

                double3 headCenter = frame.origin + axis.direction * (frame.unit * cubeHeadOffset);
                solids.push_back(makeSolid(GizmoSolidShape::Cube, frame, makeAxisMatrix(axis, headCenter, frame.unit * kScaleCubeHalfExtent, frame.unit * kScaleCubeHalfExtent), color));
            }

            double centerExtent = frame.unit * kScaleCubeHalfExtent;
            float4 centerColor = (frame.highlight & kHandleXYZMask) == kHandleXYZMask ? kHighlightColor : float4(1.0f, 1.0f, 1.0f, 1.0f);
            solids.push_back(makeSolid(GizmoSolidShape::Cube, frame, makeWorldMatrix(frame.axes[0].direction * centerExtent, frame.axes[1].direction * centerExtent, frame.axes[2].direction * centerExtent, frame.origin), centerColor));

            appendPlaneHandles(solids, frame);
        }

        Ray makeRay(const Frame& frame, float2 pixel)
        {
            double ndcX = pixel.x / static_cast<double>(frame.extent.x) * 2.0 - 1.0;
            double ndcY = 1.0 - pixel.y / static_cast<double>(frame.extent.y) * 2.0;
            double3 viewDirection(ndcX / frame.projectionX, ndcY / frame.projectionY, -1.0);
            return { frame.cameraPosition, glm::normalize(glm::transpose(frame.viewRotation) * viewDirection) };
        }

        double getViewDepth(const Frame& frame, const double3& position)
        {
            return -(frame.view * double4(position, 1.0)).z;
        }

        struct ScreenPoint
        {
            glm::dvec2 pixel;
            double depth;
        };

        std::optional<ScreenPoint> projectToPixel(const Frame& frame, const double3& position)
        {
            double4 clip = frame.viewProjection * double4(position, 1.0);
            if (clip.w <= 1e-6)
                return std::nullopt;

            return ScreenPoint{
                glm::dvec2((clip.x / clip.w * 0.5 + 0.5) * frame.extent.x, (0.5 - clip.y / clip.w * 0.5) * frame.extent.y),
                clip.w
            };
        }

        void testSegment(std::vector<HitCandidate>& candidates, GizmoHandle handle, const Frame& frame, const double3& start, const double3& end, glm::dvec2 pixel)
        {
            std::optional<ScreenPoint> startPoint = projectToPixel(frame, start);
            std::optional<ScreenPoint> endPoint = projectToPixel(frame, end);
            if (!startPoint || !endPoint)
                return;

            glm::dvec2 segment = endPoint->pixel - startPoint->pixel;
            double lengthSquared = glm::dot(segment, segment);
            double t = lengthSquared > 0.0 ? std::clamp(glm::dot(pixel - startPoint->pixel, segment) / lengthSquared, 0.0, 1.0) : 0.0;
            if (glm::distance(pixel, startPoint->pixel + segment * t) > kAxisHitTolerancePixels)
                return;

            candidates.push_back({ handle, startPoint->depth + (endPoint->depth - startPoint->depth) * t });
        }

        void testAxes(std::vector<HitCandidate>& candidates, const Frame& frame, double axisEndUnits, glm::dvec2 pixel)
        {
            for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
            {
                testSegment(candidates, static_cast<GizmoHandle>(1u << axisIndex), frame, frame.origin, frame.origin + frame.axes[axisIndex].direction * (frame.unit * axisEndUnits), pixel);
            }
        }

        std::optional<double> intersectPlane(const Ray& ray, const double3& point, const double3& normal)
        {
            double denominator = glm::dot(ray.direction, normal);
            if (std::abs(denominator) < 1e-6)
                return std::nullopt;

            double t = glm::dot(point - ray.origin, normal) / denominator;
            if (t <= 0.0)
                return std::nullopt;
            return t;
        }

        std::optional<double3> findConstraintPoint(const Ray& ray, bool isLine, const double3& origin, const double3& direction)
        {
            if (!isLine)
            {
                std::optional<double> t = intersectPlane(ray, origin, direction);
                if (!t)
                    return std::nullopt;
                return ray.origin + ray.direction * *t;
            }

            double rayAlignment = glm::dot(direction, ray.direction);
            double denominator = 1.0 - rayAlignment * rayAlignment;
            if (denominator < 1e-6)
                return std::nullopt;

            double3 offset = origin - ray.origin;
            double lineOffset = glm::dot(direction, offset);
            double rayOffset = glm::dot(ray.direction, offset);
            double s = (rayAlignment * rayOffset - lineOffset) / denominator;
            return origin + direction * s;
        }

        std::optional<std::pair<glm::dvec2, glm::dvec2>> clipSegmentToRect(glm::dvec2 start, glm::dvec2 end, glm::dvec2 extent)
        {
            const glm::dvec2 direction = end - start;
            double enter = 0.0;
            double leave = 1.0;
            auto clip = [&](double p, double q)
            {
                if (p == 0.0)
                    return q >= 0.0;

                const double ratio = q / p;
                if (p < 0.0)
                {
                    if (ratio > leave)
                        return false;
                    enter = std::max(enter, ratio);
                }
                else
                {
                    if (ratio < enter)
                        return false;
                    leave = std::min(leave, ratio);
                }
                return true;
            };

            if (!clip(-direction.x, start.x) || !clip(direction.x, extent.x - start.x) ||
                !clip(-direction.y, start.y) || !clip(direction.y, extent.y - start.y))
                return std::nullopt;
            return std::make_pair(start + direction * enter, start + direction * leave);
        }

        std::optional<std::pair<glm::dvec2, glm::dvec2>> projectSegment(const Frame& frame, const double3& start, const double3& end)
        {
            double4 clipStart = frame.viewProjection * double4(start, 1.0);
            double4 clipEnd = frame.viewProjection * double4(end, 1.0);
            if (clipStart.w < kOverlayNearW && clipEnd.w < kOverlayNearW)
                return std::nullopt;

            if (clipStart.w < kOverlayNearW)
                clipStart = glm::mix(clipStart, clipEnd, (kOverlayNearW - clipStart.w) / (clipEnd.w - clipStart.w));
            else if (clipEnd.w < kOverlayNearW)
                clipEnd = glm::mix(clipEnd, clipStart, (kOverlayNearW - clipEnd.w) / (clipStart.w - clipEnd.w));

            auto toPixel = [&](const double4& clip)
            {
                return glm::dvec2((clip.x / clip.w * 0.5 + 0.5) * frame.extent.x, (0.5 - clip.y / clip.w * 0.5) * frame.extent.y);
            };
            return clipSegmentToRect(toPixel(clipStart), toPixel(clipEnd), glm::dvec2(frame.extent.x, frame.extent.y));
        }

        double smoothStep(double edge0, double edge1, double x)
        {
            const double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
            return t * t * (3.0 - 2.0 * t);
        }

        glm::dvec2 getScreenVelocity(const Frame& frame, const double3& origin, const double3& direction, double depth)
        {
            const double step = depth * 0.01;
            std::optional<ScreenPoint> from = projectToPixel(frame, origin);
            std::optional<ScreenPoint> to = projectToPixel(frame, origin + direction * step);
            if (!from || !to)
                return glm::dvec2(0.0);
            return (to->pixel - from->pixel) / step;
        }

        double solveAxisDistance(const Frame& frame, const double3& origin, const double3& direction, double depth, glm::dvec2 startPixel, glm::dvec2 pixel)
        {
            std::optional<ScreenPoint> originPoint = projectToPixel(frame, origin);
            const glm::dvec2 velocity = getScreenVelocity(frame, origin, direction, depth);
            const double velocityLength = glm::length(velocity);
            if (!originPoint || velocityLength < 1e-9)
                return 0.0;

            const double fullGain = frame.projectionX * 0.5 * frame.extent.x / depth;
            const double ridge = kAxisScreenRidge * kAxisScreenRidge * fullGain * fullGain;
            const double effectiveVelocity = (velocityLength * velocityLength + ridge) / velocityLength;
            const glm::dvec2 screenAxis = velocity / velocityLength;
            const double k = -(frame.viewRotation * direction).z / depth;

            // 轴上一点在屏幕上离原点的距离是 s * v / (1 + s * k) 的单应形式, 反解得 s = q / (v - k * q)
            auto distanceAt = [&](glm::dvec2 cursor)
            {
                const double q = glm::dot(cursor - originPoint->pixel, screenAxis);
                if (std::abs(k) < 1e-12)
                    return q / effectiveVelocity;

                auto cursorAt = [&](double s) { return s * effectiveVelocity / (1.0 + k * s); };
                const double farQ = kAxisVanishingFraction * effectiveVelocity / k;
                const double nearQ = cursorAt((kAxisNearDepthRatio - 1.0) / k);
                const double clampedQ = std::clamp(q, std::min(farQ, nearQ), std::max(farQ, nearQ));
                return clampedQ / (effectiveVelocity - k * clampedQ);
            };
            return distanceAt(pixel) - distanceAt(startPixel);
        }

        double3 solveConstrainedTranslation(const Frame& frame, bool isLine, const double3& origin, const double3& direction, glm::dvec2 startPixel, glm::dvec2 pixel)
        {
            const double depth = getViewDepth(frame, origin);
            const glm::dvec2 mouseDelta = pixel - startPixel;
            if (isLine)
                return direction * solveAxisDistance(frame, origin, direction, depth, startPixel, pixel);

            const double fullGain = frame.projectionX * 0.5 * frame.extent.x / depth;
            const double ridge = kConstraintScreenRidge * kConstraintScreenRidge * fullGain * fullGain;

            const double3 helper = std::abs(direction.x) < 0.9 ? double3(1.0, 0.0, 0.0) : double3(0.0, 1.0, 0.0);
            const double3 tangent = glm::normalize(glm::cross(direction, helper));
            const double3 bitangent = glm::cross(direction, tangent);
            const glm::dvec2 velocityT = getScreenVelocity(frame, origin, tangent, depth);
            const glm::dvec2 velocityB = getScreenVelocity(frame, origin, bitangent, depth);
            const double a = glm::dot(velocityT, velocityT) + ridge;
            const double b = glm::dot(velocityT, velocityB);
            const double c = glm::dot(velocityB, velocityB) + ridge;
            const double rT = glm::dot(velocityT, mouseDelta);
            const double rB = glm::dot(velocityB, mouseDelta);
            const double determinant = a * c - b * b;
            const double3 screenDelta = tangent * ((c * rT - b * rB) / determinant) + bitangent * ((a * rB - b * rT) / determinant);

            const double alignment = std::abs(glm::dot(direction, glm::normalize(origin - frame.cameraPosition)));
            const double rayWeight = smoothStep(kConstraintScreenOnlyConditioning, kConstraintRayOnlyConditioning, alignment);
            if (rayWeight <= 0.0)
                return screenDelta;

            std::optional<double3> startPoint = findConstraintPoint(makeRay(frame, float2(startPixel.x, startPixel.y)), false, origin, direction);
            std::optional<double3> point = findConstraintPoint(makeRay(frame, float2(pixel.x, pixel.y)), false, origin, direction);
            const double3 saturated = screenDelta * kConstraintRayGainLimit;
            double3 rayDelta = saturated;
            if (startPoint && point)
            {
                rayDelta = *point - *startPoint;
                const double limit = glm::length(saturated);
                const double rayLength = glm::length(rayDelta);
                if (rayLength > limit)
                    rayDelta *= limit / rayLength;
            }
            return glm::mix(screenDelta, rayDelta, rayWeight);
        }

        std::optional<double> parseModalValue(const std::string& text)
        {
            if (text.empty())
                return std::nullopt;

            double value = 0.0;
            auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            return error == std::errc() ? value : 0.0;
        }

        void testPlanes(std::vector<HitCandidate>& candidates, const Frame& frame, const Ray& ray)
        {
            for (int normalIndex = 0; normalIndex < 3; ++normalIndex)
            {
                if (!isPlaneVisible(frame, normalIndex))
                    continue;

                std::optional<double> t = intersectPlane(ray, frame.origin, frame.axes[normalIndex].direction);
                if (!t)
                    continue;

                double3 hit = ray.origin + ray.direction * *t;
                double3 local = hit - frame.origin;
                double u = glm::dot(local, frame.axes[(normalIndex + 1) % 3].direction) / frame.unit;
                double v = glm::dot(local, frame.axes[(normalIndex + 2) % 3].direction) / frame.unit;
                double minimum = kPlaneOffset - kPlaneHitToleranceUnits;
                double maximum = kPlaneOffset + kPlaneSize + kPlaneHitToleranceUnits;
                if (u < minimum || u > maximum || v < minimum || v > maximum)
                    continue;

                candidates.push_back({ static_cast<GizmoHandle>(kPlaneMasks[normalIndex]), getViewDepth(frame, hit) });
            }
        }

        void testScreenHandle(std::vector<HitCandidate>& candidates, const Frame& frame, glm::dvec2 pixel)
        {
            std::optional<ScreenPoint> center = projectToPixel(frame, frame.origin);
            if (!center)
                return;

            if (glm::distance(pixel, center->pixel) > kScreenHandleRadius * kPixelsPerUnit + kScreenHandleHitTolerancePixels)
                return;

            candidates.push_back({ GizmoHandle::Screen, center->depth - frame.unit * kScreenHandleRadius });
        }

        void testRings(std::vector<HitCandidate>& candidates, const Frame& frame, const Ray& ray)
        {
            for (int ringIndex = 0; ringIndex < 3; ++ringIndex)
            {
                RingAxes ring = getRingAxes(frame, ringIndex);
                std::optional<double> t = intersectPlane(ray, frame.origin, glm::cross(ring.axis0, ring.axis1));
                if (!t)
                    continue;

                double3 hit = ray.origin + ray.direction * *t;
                double3 local = hit - frame.origin;
                double a = glm::dot(local, ring.axis0) / frame.unit;
                double b = glm::dot(local, ring.axis1) / frame.unit;
                double radius = std::sqrt(a * a + b * b);
                if (a < 0.0 || b < 0.0 || radius < kRotateInnerRadius - kRingHitToleranceUnits || radius > kRotateOuterRadius + kRingHitToleranceUnits)
                    continue;

                candidates.push_back({ static_cast<GizmoHandle>(1u << ringIndex), getViewDepth(frame, hit) });
            }
        }

        void testCenterCube(std::vector<HitCandidate>& candidates, const Frame& frame, const Ray& ray)
        {
            double halfExtent = frame.unit * kScaleCubeHalfExtent;
            double3 offset = ray.origin - frame.origin;
            double tNear = -std::numeric_limits<double>::infinity();
            double tFar = std::numeric_limits<double>::infinity();
            for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
            {
                double originLocal = glm::dot(offset, frame.axes[axisIndex].direction);
                double directionLocal = glm::dot(ray.direction, frame.axes[axisIndex].direction);
                if (std::abs(directionLocal) < 1e-12)
                {
                    if (std::abs(originLocal) > halfExtent)
                        return;
                    continue;
                }

                double t1 = (-halfExtent - originLocal) / directionLocal;
                double t2 = (halfExtent - originLocal) / directionLocal;
                tNear = std::max(tNear, std::min(t1, t2));
                tFar = std::min(tFar, std::max(t1, t2));
            }

            if (tFar < std::max(tNear, 0.0))
                return;

            double t = tNear >= 0.0 ? tNear : tFar;
            candidates.push_back({ GizmoHandle::XYZ, getViewDepth(frame, ray.origin + ray.direction * t) });
        }
    }

    GizmoHandle Gizmo::hitTest(const GizmoContext& context, float2 pixel) const
    {
        std::optional<Frame> frame = makeFrame(context, resolveSpace(mSpace, mMode), mGeoCoordSystem, GizmoHandle::None);
        if (!frame)
            return GizmoHandle::None;

        Ray ray = makeRay(*frame, pixel);
        glm::dvec2 pixelPosition(pixel.x, pixel.y);

        std::vector<HitCandidate> candidates;
        switch (mMode)
        {
        case GizmoMode::Translate:
            testAxes(candidates, *frame, kShaftLength + kConeTipOffset, pixelPosition);
            testPlanes(candidates, *frame, ray);
            testScreenHandle(candidates, *frame, pixelPosition);
            break;
        case GizmoMode::Rotate:
            testRings(candidates, *frame, ray);
            break;
        case GizmoMode::Scale:
            testAxes(candidates, *frame, kShaftLength - kScaleLengthOffset * 2.0 + kScaleCubeHeadOffset + kScaleLengthOffset + kScaleCubeHalfExtent, pixelPosition);
            testPlanes(candidates, *frame, ray);
            testCenterCube(candidates, *frame, ray);
            break;
        }

        auto nearest = std::min_element(candidates.begin(), candidates.end(), [](const HitCandidate& a, const HitCandidate& b)
        {
            return a.depth < b.depth;
        });
        return nearest != candidates.end() ? nearest->handle : GizmoHandle::None;
    }

    bool Gizmo::beginDrag(const GizmoContext& context, GizmoHandle handle, float2 pixel)
    {
        std::optional<Frame> frame = makeFrame(context, resolveSpace(mSpace, mMode), mGeoCoordSystem, GizmoHandle::None);
        if (!frame)
            return false;

        const bool isRotate = mMode == GizmoMode::Rotate;
        DragConstraint constraint;
        constraint.origin = frame->origin;
        switch (handle)
        {
        case GizmoHandle::X:
        case GizmoHandle::Y:
        case GizmoHandle::Z:
            constraint.isLine = !isRotate;
            constraint.direction = frame->axes[handle == GizmoHandle::X ? 0 : handle == GizmoHandle::Y ? 1 : 2].direction;
            break;
        case GizmoHandle::YZ:
        case GizmoHandle::XZ:
        case GizmoHandle::XY:
            if (isRotate)
                return false;
            constraint.direction = frame->axes[handle == GizmoHandle::YZ ? 0 : handle == GizmoHandle::XZ ? 1 : 2].direction;
            break;
        case GizmoHandle::Screen:
            if (mMode != GizmoMode::Translate)
                return false;
            constraint.direction = frame->directionToOrigin;
            break;
        case GizmoHandle::XYZ:
            if (mMode != GizmoMode::Scale)
                return false;
            constraint.direction = frame->directionToOrigin;
            break;
        default:
            return false;
        }

        mDragMode = mMode;
        mDragHandle = handle;
        mDragConstraint = constraint;
        mDragAxes = { frame->axes[0].direction, frame->axes[1].direction, frame->axes[2].direction };
        mDragAngle = 0.0;
        mDragLastAngle = 0.0;
        mDragStartPixel = glm::dvec2(pixel.x, pixel.y);

        if (mMode == GizmoMode::Scale)
        {
            // 照 UE ConvertMouseToAxis_Scale: 沿手柄包含的各根轴在屏幕上方向之和移动鼠标来缩放
            glm::dvec2 screenAxis(0.0);
            std::optional<ScreenPoint> originPoint = projectToPixel(*frame, frame->origin);
            for (int axisIndex = 0; axisIndex < 3 && originPoint; ++axisIndex)
            {
                if (((static_cast<uint32_t>(handle) >> axisIndex) & 1u) == 0)
                    continue;

                std::optional<ScreenPoint> tipPoint = projectToPixel(*frame, frame->origin + frame->axes[axisIndex].direction * (frame->unit * kShaftLength));
                glm::dvec2 axisOnScreen = tipPoint ? tipPoint->pixel - originPoint->pixel : glm::dvec2(0.0);
                if (glm::length(axisOnScreen) > 1e-6)
                    screenAxis += glm::normalize(axisOnScreen);
            }
            // 轴方向在屏幕上互相抵消或者指向镜头时退回"向上放大"
            mDragScreenAxis = glm::length(screenAxis) > 1e-6 ? glm::normalize(screenAxis) : glm::dvec2(0.0, -1.0);
            mDragging = true;
            return true;
        }

        std::optional<double3> startPoint = findConstraintPoint(makeRay(*frame, pixel), constraint.isLine, constraint.origin, constraint.direction);
        if (!startPoint)
            return false;

        if (isRotate && glm::length(*startPoint - constraint.origin) < 1e-9)
            return false;

        mDragStartPoint = *startPoint;
        mDragging = true;
        return true;
    }

    std::optional<GizmoDelta> Gizmo::updateDrag(const GizmoContext& context, float2 pixel)
    {
        if (!mDragging)
            return std::nullopt;

        GizmoDelta delta;

        if (mDragMode == GizmoMode::Scale)
        {
            double pixels = glm::dot(mDragScreenAxis, glm::dvec2(pixel.x, pixel.y) - mDragStartPixel);
            uint32_t bits = static_cast<uint32_t>(mDragHandle);
            for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
            {
                if ((bits >> axisIndex) & 1u)
                    delta.scale[axisIndex] = kScaleDeltaPerPixel * pixels;
            }
            return delta;
        }

        std::optional<Frame> frame = makeFrame(context, resolveSpace(mSpace, mDragMode), mGeoCoordSystem, GizmoHandle::None);
        if (!frame)
            return std::nullopt;

        if (mDragMode == GizmoMode::Translate)
        {
            delta.translation = solveConstrainedTranslation(*frame, mDragConstraint.isLine, mDragConstraint.origin, mDragConstraint.direction, mDragStartPixel, glm::dvec2(pixel.x, pixel.y));
            return delta;
        }

        std::optional<double3> point = findConstraintPoint(makeRay(*frame, pixel), mDragConstraint.isLine, mDragConstraint.origin, mDragConstraint.direction);
        if (!point)
            return std::nullopt;

        double3 offset = *point - mDragConstraint.origin;
        switch (mDragMode)
        {
        case GizmoMode::Translate:
            break;
        case GizmoMode::Rotate:
        {
            if (glm::length(offset) < 1e-9)
                return std::nullopt;

            double3 startOffset = mDragStartPoint - mDragConstraint.origin;
            double angle = std::atan2(glm::dot(glm::cross(startOffset, offset), mDragConstraint.direction), glm::dot(startOffset, offset));
            double step = angle - mDragLastAngle;
            if (step > kPi)
                step -= 2.0 * kPi;
            else if (step < -kPi)
                step += 2.0 * kPi;
            mDragAngle += step;
            mDragLastAngle = angle;

            delta.rotationAxis = mDragConstraint.direction;
            delta.rotationAngle = mDragAngle;
            break;
        }
        case GizmoMode::Scale:
            break;
        }

        return delta;
    }

    bool Gizmo::beginModal(const GizmoContext& context, float2 pixel)
    {
        std::optional<Frame> frame = makeFrame(context, resolveSpace(mSpace, mMode), mGeoCoordSystem, GizmoHandle::None);
        if (!frame)
            return false;

        std::optional<ScreenPoint> pivot = projectToPixel(*frame, frame->origin);
        if (!pivot)
            return false;

        mModal = ModalState{};
        mModal.active = true;
        mModal.mode = mMode;
        mModal.origin = frame->origin;
        mModal.axes = { frame->axes[0].direction, frame->axes[1].direction, frame->axes[2].direction };
        mModal.viewDirection = frame->directionToOrigin;
        mModal.cameraRight = glm::transpose(frame->viewRotation) * double3(1.0, 0.0, 0.0);
        mModal.pivotPixel = pivot->pixel;
        mModal.startPixel = glm::dvec2(pixel.x, pixel.y);
        return true;
    }

    void Gizmo::toggleModalAxis(int axisIndex, bool plane) noexcept
    {
        if (mModal.axis == axisIndex && mModal.plane == plane)
        {
            mModal.axis = -1;
            mModal.plane = false;
            return;
        }

        mModal.axis = axisIndex;
        mModal.plane = plane;
    }

    void Gizmo::typeModalChar(char c)
    {
        std::string& text = mModal.text;
        if (c == '-')
        {
            if (!text.empty() && text.front() == '-')
                text.erase(0, 1);
            else
                text.insert(0, 1, '-');
            return;
        }

        if ((c == '.' && text.find('.') != std::string::npos) || text.size() >= kModalMaxTextLength)
            return;
        text.push_back(c);
    }

    void Gizmo::eraseModalChar()
    {
        if (!mModal.text.empty())
            mModal.text.pop_back();
    }

    std::optional<GizmoDelta> Gizmo::updateModal(const GizmoContext& context, float2 pixel)
    {
        if (!mModal.active)
            return std::nullopt;

        std::optional<Frame> frame = makeFrame(context, resolveSpace(mSpace, mModal.mode), mGeoCoordSystem, GizmoHandle::None);
        if (!frame)
            return std::nullopt;

        std::optional<double> typed = parseModalValue(mModal.text);
        const glm::dvec2 mouse(pixel.x, pixel.y);
        const glm::dvec2 pivotOffset = mouse - mModal.pivotPixel;
        const double pivotDistance = glm::length(pivotOffset);
        GizmoDelta delta;

        switch (mModal.mode)
        {
        case GizmoMode::Translate:
        {
            const bool isLine = mModal.axis >= 0 && !mModal.plane;
            const double3 direction = mModal.axis >= 0 ? mModal.axes[mModal.axis] : mModal.viewDirection;
            if (typed)
            {
                const double3 typedDirection = mModal.axis < 0 ? mModal.cameraRight : mModal.plane ? mModal.axes[(mModal.axis + 1) % 3] : direction;
                delta.translation = typedDirection * *typed;
                mModal.value = *typed;
                break;
            }

            delta.translation = solveConstrainedTranslation(*frame, isLine, mModal.origin, direction, mModal.startPixel, mouse);
            mModal.value = isLine ? glm::dot(delta.translation, direction) : glm::length(delta.translation);
            break;
        }
        case GizmoMode::Rotate:
        {
            const double3 axis = mModal.axis >= 0 ? mModal.axes[mModal.axis] : -mModal.viewDirection;
            if (typed)
            {
                delta.rotationAngle = *typed * kPi / 180.0;
            }
            else
            {
                if (pivotDistance >= kModalMinPivotDistance)
                {
                    double current = std::atan2(pivotOffset.y, pivotOffset.x);
                    if (mModal.hasStartAngle)
                    {
                        double step = current - mModal.lastAngle;
                        if (step > kPi)
                            step -= 2.0 * kPi;
                        else if (step < -kPi)
                            step += 2.0 * kPi;
                        mModal.angle += step;
                    }
                    else
                    {
                        mModal.baselinePixel = mouse;
                    }
                    mModal.hasStartAngle = true;
                    mModal.lastAngle = current;
                }
                // 像素角度(y 向下)顺时针增大, 和轴背向相机时的正方向一致
                delta.rotationAngle = glm::dot(axis, mModal.viewDirection) >= 0.0 ? mModal.angle : -mModal.angle;
            }
            delta.rotationAxis = axis;
            mModal.value = delta.rotationAngle * 180.0 / kPi;
            break;
        }
        case GizmoMode::Scale:
        {
            double factor;
            if (typed)
            {
                factor = *typed;
            }
            else
            {
                double startDistance = std::max(glm::length(mModal.startPixel - mModal.pivotPixel), kModalMinPivotDistance);
                factor = pivotDistance / startDistance;
            }

            if (mModal.axis < 0)
            {
                delta.scaleFactor = double3(factor);
            }
            else if (mModal.plane)
            {
                delta.scaleFactor[(mModal.axis + 1) % 3] = factor;
                delta.scaleFactor[(mModal.axis + 2) % 3] = factor;
            }
            else
            {
                delta.scaleFactor[mModal.axis] = factor;
            }
            mModal.value = factor;
            break;
        }
        }

        return delta;
    }

    std::string Gizmo::getModalDescription() const
    {
        static const char* const kModeNames[] = { "Move", "Rotate", "Scale" };
        static const char* const kAxisNames[] = { "X", "Y", "Z" };
        static const char* const kPlaneNames[] = { "YZ", "XZ", "XY" };
        static const char* const kUnits[] = { " m", " deg", "" };

        std::string description = kModeNames[static_cast<int>(mModal.mode)];
        if (mModal.axis >= 0)
        {
            description += ' ';
            description += mModal.plane && mModal.mode != GizmoMode::Rotate ? kPlaneNames[mModal.axis] : kAxisNames[mModal.axis];
            if (resolveSpace(mSpace, mModal.mode) == GizmoSpace::Local && mModal.mode != GizmoMode::Scale)
                description += " (Local)";
            else if (mSpace == GizmoSpace::Globe && mModal.mode != GizmoMode::Scale)
                description += " (Globe)";
        }
        description += ": ";

        if (mModal.text.empty())
        {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%.3f", mModal.value);
            description += buffer;
        }
        else
        {
            description += mModal.text;
        }
        description += kUnits[static_cast<int>(mModal.mode)];
        return description;
    }

    std::vector<GizmoOverlayLine> Gizmo::buildModalOverlay(const GizmoContext& context, float2 mousePixel) const
    {
        std::vector<GizmoOverlayLine> lines;
        if (!mModal.active)
            return lines;

        std::optional<Frame> frame = makeFrame(context, resolveSpace(mSpace, mModal.mode), mGeoCoordSystem, GizmoHandle::None, &mModal.axes);
        if (!frame)
            return lines;

        if (mModal.axis >= 0)
        {
            const bool planeLines = mModal.plane;
            const double halfLength = std::max(kModalAxisLineLength, glm::length(mModal.origin - frame->cameraPosition) * kModalAxisLineDistanceRatio);
            const int lineAxes[2] = { planeLines ? (mModal.axis + 1) % 3 : mModal.axis, (mModal.axis + 2) % 3 };
            for (int i = 0; i < (planeLines ? 2 : 1); ++i)
            {
                const double3 direction = mModal.axes[lineAxes[i]];
                std::optional<std::pair<glm::dvec2, glm::dvec2>> segment = projectSegment(*frame, mModal.origin - direction * halfLength, mModal.origin + direction * halfLength);
                if (!segment)
                    continue;

                const float4& linear = frame->axes[lineAxes[i]].color;
                float4 color(
                    glm::mix(std::pow(linear.x, 1.0f / 2.2f), 1.0f, kModalAxisLineLift),
                    glm::mix(std::pow(linear.y, 1.0f / 2.2f), 1.0f, kModalAxisLineLift),
                    glm::mix(std::pow(linear.z, 1.0f / 2.2f), 1.0f, kModalAxisLineLift),
                    1.0f
                );
                lines.push_back({ float2(segment->first.x, segment->first.y), float2(segment->second.x, segment->second.y), color, false });
            }
        }

        if (mModal.mode != GizmoMode::Translate)
            lines.push_back({ float2(mModal.pivotPixel.x, mModal.pivotPixel.y), mousePixel, float4(1.0f, 1.0f, 1.0f, 0.8f), true });

        return lines;
    }

    std::vector<GizmoSolid> Gizmo::build(const GizmoContext& context) const
    {
        std::vector<GizmoSolid> solids;
        const bool rotateDragging = mDragging && mDragMode == GizmoMode::Rotate && mMode == GizmoMode::Rotate;
        const bool rotateModal = mModal.active && mModal.mode == GizmoMode::Rotate && mModal.axis >= 0;

        const std::array<double3, 3>* frozenAxes = rotateModal ? &mModal.axes : rotateDragging ? &mDragAxes : nullptr;
        std::optional<Frame> frame = makeFrame(context, resolveSpace(mSpace, mMode), mGeoCoordSystem, mHighlightedHandle, frozenAxes);
        if (!frame)
            return solids;

        if (mModal.active)
        {
            if (rotateModal)
            {
                double3 startOffset = frame->axes[kRingArcAxes[mModal.axis][0]].direction;
                if (mModal.hasStartAngle)
                {
                    const Ray ray = makeRay(*frame, float2(mModal.baselinePixel.x, mModal.baselinePixel.y));
                    const double3 normal = mModal.axes[mModal.axis];
                    std::optional<double> t = std::abs(glm::dot(ray.direction, normal)) >= kModalPlaneMinCos ? intersectPlane(ray, mModal.origin, normal) : std::nullopt;
                    if (t)
                        startOffset = ray.origin + ray.direction * *t - mModal.origin;
                }
                appendRotateDrag(solids, *frame, mModal.axis, startOffset, mModal.value * kPi / 180.0);
            }
            return solids;
        }

        switch (mMode)
        {
        case GizmoMode::Translate: appendTranslate(solids, *frame); break;
        case GizmoMode::Rotate:
            if (rotateDragging)
            {
                int ringIndex = mDragHandle == GizmoHandle::X ? 0 : mDragHandle == GizmoHandle::Y ? 1 : 2;
                appendRotateDrag(solids, *frame, ringIndex, mDragStartPoint - mDragConstraint.origin, mDragAngle);
            }
            else
            {
                appendRotate(solids, *frame);
            }
            break;
        case GizmoMode::Scale: appendScale(solids, *frame); break;
        }

        return solids;
    }
}
