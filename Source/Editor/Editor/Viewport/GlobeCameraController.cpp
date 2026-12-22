#include "GlobeCameraController.h"
#include "EditorCamera.h"

#include <Core/Geospatial/GeoMath.h>

#include <Engine/Component/Renderer/GlobeRenderer.h>
#include <Engine/Context.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Input/InputSystem.h>

#include <HypImGui/ImGuiDragCapture.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace hyp::ed
{
    namespace
    {
        constexpr int kMouseButtonLeft = 0;
        constexpr int kMouseButtonRight = 1;

        constexpr double kMinRange = 1.0;
        constexpr double kMaxRange = 4.0e7;
        constexpr double kMinOrbitElevationDeg = 1.0;
        constexpr double kMinPitchDeg = -89.0;
        constexpr double kMaxPitchDeg = -1.0;
        constexpr double kMinCameraHeight = 0.1;
        constexpr double kGlobeRescanSeconds = 1.0;
        constexpr double kMaxLatitudeDeg = 85.0;
        constexpr double kRotateDegreesPerPixel = 0.25;
        constexpr double kMinGroundStretchSin = 0.15;
        constexpr double kMinLevelSin = 0.05;
        constexpr double kMinCosLatitude = 0.01;
        constexpr double kZoomSpeed = 0.1;
        constexpr double kMinZoomFactor = 0.01;
        constexpr double kMinMoveSpeed = 1.0e-3;
        constexpr double kMaxMoveSpeed = 1.0e8;
        constexpr double kSpeedScrollUpFactor = 1.1;
        constexpr double kSpeedScrollDownFactor = 0.9;
        constexpr double kMoveDamping = 10.0;
        constexpr double kMaxDampingPerFrame = 0.75;
        constexpr double kMaxDeltaTime = 1.0;
        constexpr double kStopSpeedPerScale = 1e-7;

        struct LocalAxes
        {
            double3 east;
            double3 north;
            double3 up;
        };

        LocalAxes makeLocalAxes(double longitudeDeg, double latitudeDeg)
        {
            const double lon = glm::radians(longitudeDeg);
            const double lat = glm::radians(latitudeDeg);
            return LocalAxes{
                double3(-std::sin(lon), std::cos(lon), 0.0),
                double3(-std::sin(lat) * std::cos(lon), -std::sin(lat) * std::sin(lon), std::cos(lat)),
                double3(std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat))
            };
        }
    }

    GlobeCameraController::Frame GlobeCameraController::computeFrame() const
    {
        const Ellipsoid ellipsoid = Ellipsoid::wgs84();
        const LocalAxes axes = makeLocalAxes(mLongitudeDeg, mLatitudeDeg);
        const auto toWorld = [&axes](const double3& v)
        {
            return axes.east * v.x + axes.north * v.y + axes.up * v.z;
        };

        Frame frame;
        frame.forward = toWorld(mOrientation * double3(0.0, 0.0, -1.0));
        frame.right = toWorld(mOrientation * double3(1.0, 0.0, 0.0));
        frame.up = toWorld(mOrientation * double3(0.0, 1.0, 0.0));

        const double3 target = geoToEcef(ellipsoid, GeoCoord{ mLongitudeDeg, mLatitudeDeg, mTargetHeight });
        frame.position = target + toWorld(mOrbitDirection) * mRange;

        const GeoCoord cameraGeo = ecefToGeo(ellipsoid, frame.position);
        const double minCameraHeight = mCameraGroundHeight + kMinCameraHeight;
        frame.clearanceLift = 0.0;
        if (cameraGeo.height < minCameraHeight)
        {
            frame.clearanceLift = minCameraHeight - cameraGeo.height;
            frame.position += makeLocalAxes(cameraGeo.longitude, cameraGeo.latitude).up * frame.clearanceLift;
        }

        return frame;
    }

    bool GlobeCameraController::syncFromCamera(const EditorCamera& camera)
    {
        return syncFromPose(camera.getPosition(), double3(camera.getForward()), double3(camera.getUp()));
    }

    bool GlobeCameraController::syncFromPose(const double3& origin, const double3& forward, const double3& up)
    {
        const Ellipsoid ellipsoid = Ellipsoid::wgs84();
        const double forwardLength = glm::length(forward);
        if (!std::isfinite(forwardLength) || forwardLength < 1.0e-12)
            return false;
        const double3 direction = forward / forwardLength;
        double distance = 0.0;
        if (!intersectRayEllipsoid(ellipsoid, origin, direction, 0.0, distance))
            return false;

        const GeoCoord hit = ecefToGeo(ellipsoid, origin + direction * distance);
        if (std::abs(hit.latitude) > kMaxLatitudeDeg || distance < kMinRange || distance > kMaxRange)
            return false;
        const LocalAxes axes = makeLocalAxes(hit.longitude, hit.latitude);
        const auto toLocal = [&axes](const double3& v)
        {
            return double3(glm::dot(v, axes.east), glm::dot(v, axes.north), glm::dot(v, axes.up));
        };
        const double3 localForward = toLocal(direction);
        const double3 vertical(0.0, 0.0, 1.0);
        const double3 upHint = glm::length(glm::cross(localForward, vertical)) > kMinLevelSin ? vertical : toLocal(up);
        const double3 right = glm::cross(localForward, upHint);
        const double rightLength = glm::length(right);
        if (!std::isfinite(rightLength) || rightLength < 1.0e-12)
            return false;
        const double3 localRight = right / rightLength;
        const double3 localUp = glm::cross(localRight, localForward);
        mOrientation = glm::normalize(glm::quat_cast(glm::dmat3(localRight, localUp, -localForward)));
        mOrbitDirection = -localForward;
        mLongitudeDeg = hit.longitude;
        mLatitudeDeg = hit.latitude;
        mTargetHeight = hit.height;
        mRange = distance;
        ++mGroundQuery->epoch;
        mGroundQuery->hasResult = false;
        return true;
    }

    double GlobeCameraController::getViewHeadingRadians() const
    {
        // 使用右轴的地面投影，避免视线跨过正俯视时航向反转。
        const double3 right = mOrientation * double3(1.0, 0.0, 0.0);
        if (right.x * right.x + right.y * right.y > 1.0e-12)
            return std::atan2(-right.y, right.x);
        const double3 up = mOrientation * double3(0.0, 1.0, 0.0);
        return std::atan2(up.x, up.y);
    }

    bool GlobeCameraController::bindTargetToPoint(const double3& point)
    {
        const Frame frame = computeFrame();
        const double3 offset = frame.position - point;
        const double distance = glm::length(offset);
        const GeoCoord geo = ecefToGeo(Ellipsoid::wgs84(), point);
        if (!geo.isValid() || !std::isfinite(distance) || distance < kMinRange || distance > kMaxRange || std::abs(geo.latitude) > kMaxLatitudeDeg)
            return false;

        const LocalAxes axes = makeLocalAxes(geo.longitude, geo.latitude);
        const auto toLocal = [&axes](const double3& v)
        {
            return double3(glm::dot(v, axes.east), glm::dot(v, axes.north), glm::dot(v, axes.up));
        };
        // 更换参考坐标系，不改变世界空间位置、姿态或支点的屏幕坐标。
        const double3 forward = toLocal(frame.forward);
        const double viewPitch = glm::degrees(std::asin(std::clamp(forward.z, -1.0, 1.0)));
        if (viewPitch < kMinPitchDeg || viewPitch > kMaxPitchDeg)
            return false;
        const double3 levelRight = glm::normalize(glm::cross(forward, double3(0.0, 0.0, 1.0)));
        if (glm::dot(toLocal(frame.up), glm::cross(levelRight, forward)) <= 0.0)
            return false;
        mOrientation = glm::normalize(glm::quat_cast(glm::dmat3(
            toLocal(frame.right), toLocal(frame.up), -toLocal(frame.forward))));
        mOrbitDirection = toLocal(offset / distance);
        mLongitudeDeg = geo.longitude;
        mLatitudeDeg = geo.latitude;
        mTargetHeight = geo.height;
        mRange = distance;
        ++mGroundQuery->epoch;
        mGroundQuery->hasResult = false;
        return true;
    }

    // 按 CesiumJS tilt3DOnEllipsoid / Camera.rotateVertical 的受约束轨道旋转流程实现。
    // 位置和完整姿态使用同一个旋转，水平与俯仰分别处理。
    void GlobeCameraController::rotateAroundTarget(double yawRadians, double pitchRadians)
    {
        const double3 axis(0.0, 0.0, 1.0);
        const glm::dquat yaw = glm::angleAxis(yawRadians, axis);
        mOrientation = glm::normalize(yaw * mOrientation);
        mOrbitDirection = glm::normalize(yaw * mOrbitDirection);

        const double angleToAxis = std::acos(std::clamp(mOrbitDirection.z, -1.0, 1.0));
        const double minAngle = glm::radians(90.0 + kMinPitchDeg);
        const double maxAngle = glm::radians(90.0 + kMaxPitchDeg);
        const double targetAngle = std::clamp(angleToAxis + pitchRadians, minAngle, maxAngle);
        const double3 tangent = glm::cross(axis, mOrbitDirection);
        const double tangentLength = glm::length(tangent);
        if (tangentLength < 1.0e-8)
            return;
        const glm::dquat pitch = glm::angleAxis(targetAngle - angleToAxis, tangent / tangentLength);
        mOrientation = glm::normalize(pitch * mOrientation);
        mOrbitDirection = glm::normalize(pitch * mOrbitDirection);
    }

    void GlobeCameraController::applyToCamera(EditorCamera& camera)
    {
        const Frame frame = computeFrame();
        camera.setOrientation(float3(frame.forward), float3(frame.up));
        camera.setPosition(frame.position);
        mLastPosition = camera.getPosition();
        mLastForward = camera.getForward();
        mLastUp = camera.getUp();
    }

    GlobeRenderer* GlobeCameraController::findGlobeRenderer(Scene& scene, double deltaTime)
    {
        if (mGlobeRendererGuid.isValid())
        {
            if (Component* component = scene.findComponent(mGlobeRendererGuid))
                return static_cast<GlobeRenderer*>(component);
        }

        mGlobeRescanTimer -= deltaTime;
        if (mGlobeRescanTimer > 0.0)
            return nullptr;
        mGlobeRescanTimer = kGlobeRescanSeconds;

        mGlobeRendererGuid = Guid();
        for (Entity* const& entity : scene.getEntities())
        {
            if (GlobeRenderer* globe = entity->getComponent<GlobeRenderer>())
            {
                mGlobeRendererGuid = globe->getGuid();
                return globe;
            }
        }
        return nullptr;
    }

    void GlobeCameraController::updateGroundHeights(Scene& scene, double deltaTime)
    {
        GlobeRenderer* globe = findGlobeRenderer(scene, deltaTime);
        if (!globe)
        {
            mCameraGroundHeight = 0.0;
            mTargetGroundHeight = 0.0;
            return;
        }

        GroundQuery& query = *mGroundQuery;
        if (query.hasResult)
        {
            mCameraGroundHeight = query.cameraGround;
            mTargetGroundHeight = query.targetGround;
        }

        if (!query.inFlight)
        {
            const GeoCoord cameraGeo = ecefToGeo(Ellipsoid::wgs84(), computeFrame().position);
            query.inFlight = true;
            globe->queryElevations(
                { double2(cameraGeo.longitude, cameraGeo.latitude), double2(mLongitudeDeg, mLatitudeDeg) },
                [state = mGroundQuery, epoch = query.epoch](std::vector<GlobeElevationSample> samples)
                {
                    state->inFlight = false;
                    if (state->epoch != epoch || samples.size() < 2)
                        return;
                    state->hasResult = true;
                    state->cameraGround = samples[0].valid ? static_cast<double>(samples[0].elevation) : 0.0;
                    state->targetGround = samples[1].valid ? static_cast<double>(samples[1].elevation) : 0.0;
                }
            );
        }
    }

    float GlobeCameraController::getMoveSpeed() const noexcept
    {
        return static_cast<float>(mMoveSpeed);
    }

    void GlobeCameraController::setMoveSpeed(float speed) noexcept
    {
        mMoveSpeed = std::clamp(static_cast<double>(speed), kMinMoveSpeed, kMaxMoveSpeed);
    }

    bool GlobeCameraController::intersectCursorRay(
        const Frame& frame, double2 cursorPixels, double2 viewportSize, double tanHalfFovX, double3& outDirection, double& outDistance) const
    {
        const double aspect = viewportSize.x / viewportSize.y;
        const double ndcX = 2.0 * cursorPixels.x / viewportSize.x - 1.0;
        const double ndcY = 1.0 - 2.0 * cursorPixels.y / viewportSize.y;
        outDirection = glm::normalize(
            frame.forward + frame.right * (ndcX * tanHalfFovX) + frame.up * (ndcY * tanHalfFovX / aspect)
        );
        return intersectRayEllipsoid(Ellipsoid::wgs84(), frame.position, outDirection, mTargetGroundHeight, outDistance);
    }

    bool GlobeCameraController::pickSurfacePoint(const Frame& frame, const ViewportInput& input, double tanHalfFovX, double3& outPoint) const
    {
        const Ellipsoid ellipsoid = Ellipsoid::wgs84();
        double3 direction;
        double distance = 0.0;
        if (!intersectCursorRay(
                frame, double2(input.cursorX, input.cursorY), double2(input.viewportWidth, input.viewportHeight), tanHalfFovX, direction, distance))
            return false;

        const GeoCoord hit = ecefToGeo(ellipsoid, frame.position + direction * distance);
        outPoint = geoToEcef(ellipsoid, GeoCoord{ hit.longitude, hit.latitude, mTargetGroundHeight });
        return true;
    }

    void GlobeCameraController::moveTargetOnGround(double metersEast, double metersNorth)
    {
        const double semiMajorAxis = Ellipsoid::wgs84().semiMajorAxis;
        const double cosLatitude = std::max(std::cos(glm::radians(mLatitudeDeg)), kMinCosLatitude);
        mLongitudeDeg = normalizeLongitude(mLongitudeDeg + glm::degrees(metersEast / (semiMajorAxis * cosLatitude)));
        mLatitudeDeg = std::clamp(mLatitudeDeg + glm::degrees(metersNorth / semiMajorAxis), -kMaxLatitudeDeg, kMaxLatitudeDeg);
    }

    void GlobeCameraController::stepMoveVelocity(const double3& acceleration, double deltaTime, double speedScale)
    {
        mMoveVelocity += acceleration * deltaTime;
        mMoveVelocity -= mMoveVelocity * std::clamp(kMoveDamping * deltaTime, 0.0, kMaxDampingPerFrame);
        const double stopSpeed = speedScale * kStopSpeedPerScale;
        if (glm::dot(mMoveVelocity, mMoveVelocity) < stopSpeed * stopSpeed)
            mMoveVelocity = double3(0.0);
    }

    void GlobeCameraController::beginFocus(EditorCamera& camera, const double3& center, double distance)
    {
        mFocusAnimation.reset();

        const GeoCoord geo = ecefToGeo(Ellipsoid::wgs84(), center);
        if (!geo.isValid() || !std::isfinite(distance) || !syncFromCamera(camera))
        {
            ICameraController::beginFocus(camera, center, distance);
            return;
        }

        FocusAnimation animation;
        animation.from = FocusPose{ mLongitudeDeg, mLatitudeDeg, mTargetHeight, mRange, mOrbitDirection };
        animation.to = FocusPose{
            geo.longitude,
            std::clamp(geo.latitude, -kMaxLatitudeDeg, kMaxLatitudeDeg),
            geo.height,
            std::clamp(distance, kMinRange, kMaxRange),
            glm::normalize(-(mOrientation * double3(0.0, 0.0, -1.0)))
        };
        mFocusAnimation = animation;
    }

    void GlobeCameraController::applyFocus(EditorCamera& camera, double progress)
    {
        if (!mFocusAnimation)
        {
            ICameraController::applyFocus(camera, progress);
            return;
        }

        const FocusPose& from = mFocusAnimation->from;
        const FocusPose& to = mFocusAnimation->to;
        mLongitudeDeg = normalizeLongitude(from.longitudeDeg + std::remainder(to.longitudeDeg - from.longitudeDeg, 360.0) * progress);
        mLatitudeDeg = glm::mix(from.latitudeDeg, to.latitudeDeg, progress);
        mTargetHeight = glm::mix(from.targetHeight, to.targetHeight, progress);
        mRange = glm::mix(from.range, to.range, progress);
        const double3 orbit = glm::mix(from.orbitDirection, to.orbitDirection, progress);
        mOrbitDirection = glm::length(orbit) > 1.0e-6 ? glm::normalize(orbit) : to.orbitDirection;

        ++mGroundQuery->epoch;
        mGroundQuery->hasResult = false;
        mTargetHeight += computeFrame().clearanceLift;
        applyToCamera(camera);
    }

    void GlobeCameraController::onTick(EditorCamera& camera, Scene& scene, const ViewportInput& input, float deltaTime)
    {
        if (input.hovered)
        {
            if (input.mousePressed[kMouseButtonLeft])
                mButtonCaptured[kMouseButtonLeft] = true;
            if (input.mousePressed[kMouseButtonRight])
                mButtonCaptured[kMouseButtonRight] = true;
        }
        if (!input.mouseDown[kMouseButtonLeft])
            mButtonCaptured[kMouseButtonLeft] = false;
        if (!input.mouseDown[kMouseButtonRight])
            mButtonCaptured[kMouseButtonRight] = false;

        const bool panActive = mButtonCaptured[kMouseButtonLeft];
        const bool rotateActive = mButtonCaptured[kMouseButtonRight];
        const bool lookActive = panActive || rotateActive;

        if (panActive && !mPanWasActive)
            mPanCursor = double2(input.cursorX, input.cursorY);
        mPanWasActive = panActive;

        if (lookActive != mWasLookActive)
            SetCursorCaptured(Context::get().getInputSystem().getWindow(), lookActive);
        const bool justActivated = lookActive && !mWasLookActive;
        mWasLookActive = lookActive;

        bool dirty = false;
        if (!mInitialized || camera.getPosition() != mLastPosition || camera.getForward() != mLastForward || camera.getUp() != mLastUp)
        {
            if (syncFromCamera(camera))
            {
                dirty = true;
            }
            else
            {
                dirty = !mInitialized;
            }
            mInitialized = true;
        }

        const double moveDeltaTime = std::min(static_cast<double>(deltaTime), kMaxDeltaTime);
        updateGroundHeights(scene, moveDeltaTime);

        const double tanHalfFovX = std::tan(0.5 * glm::radians(static_cast<double>(camera.getFov())));

        const bool rotateJustActivated = rotateActive && !mRotateWasActive;
        mRotateWasActive = rotateActive;
        if (rotateJustActivated && input.viewportWidth >= 1.0f && input.viewportHeight >= 1.0f)
        {
            const Frame frame = computeFrame();
            double3 direction;
            double distance = 0.0;
            if (intersectCursorRay(
                    frame, double2(input.viewportWidth * 0.5, input.viewportHeight * 0.5), double2(input.viewportWidth, input.viewportHeight), tanHalfFovX, direction, distance))
                bindTargetToPoint(frame.position + direction * distance);
        }

        if (lookActive)
        {
            const double2 drag(input.mouseDeltaX, -input.mouseDeltaY);
            if (!mJustActivatedLastFrame && drag != double2(0.0))
            {
                if (rotateActive)
                {
                    rotateAroundTarget(
                        glm::radians(-drag.x * kRotateDegreesPerPixel), glm::radians(drag.y * kRotateDegreesPerPixel));
                }

                if (panActive)
                {
                    const double heading = getViewHeadingRadians();
                    double metersPerPixel = 2.0 * mRange * tanHalfFovX / std::max(static_cast<double>(input.viewportWidth), 1.0);
                    double groundStretch = 1.0 / std::max(std::abs(mOrbitDirection.z), kMinGroundStretchSin);

                    const Frame frame = computeFrame();
                    double3 grabDirection;
                    double grabDistance = 0.0;
                    if (input.viewportWidth >= 1.0f && input.viewportHeight >= 1.0f
                        && intersectCursorRay(
                            frame, mPanCursor, double2(input.viewportWidth, input.viewportHeight), tanHalfFovX, grabDirection, grabDistance))
                    {
                        const GeoCoord grabbed = ecefToGeo(Ellipsoid::wgs84(), frame.position + grabDirection * grabDistance);
                        metersPerPixel = 2.0 * grabDistance * tanHalfFovX / static_cast<double>(input.viewportWidth);
                        groundStretch = 1.0 / std::max(std::abs(glm::dot(grabDirection, makeLocalAxes(grabbed.longitude, grabbed.latitude).up)), kMinGroundStretchSin);
                    }
                    const double right = -drag.x * metersPerPixel;
                    const double forward = -drag.y * metersPerPixel * groundStretch;
                    const double metersEast = right * std::cos(heading) + forward * std::sin(heading);
                    const double metersNorth = -right * std::sin(heading) + forward * std::cos(heading);

                    moveTargetOnGround(metersEast, metersNorth);
                }
                dirty = true;
            }
            mJustActivatedLastFrame = justActivated;
        }
        else
        {
            mJustActivatedLastFrame = false;
        }

        double3 impulse(0.0);
        if (lookActive)
        {
            impulse.x = (input.moveRight ? 1.0 : 0.0) - (input.moveLeft ? 1.0 : 0.0);
            impulse.y = (input.moveForward ? 1.0 : 0.0) - (input.moveBackward ? 1.0 : 0.0);
            impulse.z = (input.moveUp ? 1.0 : 0.0) - (input.moveDown ? 1.0 : 0.0);
        }
        stepMoveVelocity(impulse * (mMoveSpeed * kMoveDamping), moveDeltaTime, mMoveSpeed);
        if (mMoveVelocity != double3(0.0))
        {
            const double heading = getViewHeadingRadians();
            const double right = mMoveVelocity.x * moveDeltaTime;
            const double forward = mMoveVelocity.y * moveDeltaTime;
            moveTargetOnGround(right * std::cos(heading) + forward * std::sin(heading), -right * std::sin(heading) + forward * std::cos(heading));
            mTargetHeight = std::min(mTargetHeight + mMoveVelocity.z * moveDeltaTime, kMaxRange);
            dirty = true;
        }

        if (input.scrollY != 0.0f && lookActive)
        {
            const double factor = std::pow(
                input.scrollY > 0.0f ? kSpeedScrollUpFactor : kSpeedScrollDownFactor, std::abs(static_cast<double>(input.scrollY)));
            setMoveSpeed(static_cast<float>(mMoveSpeed * factor));
        }
        else if (input.scrollY != 0.0f && input.hovered)
        {
            const double newRange = std::clamp(
                mRange * std::max(kMinZoomFactor, 1.0 - static_cast<double>(input.scrollY) * kZoomSpeed), kMinRange, kMaxRange);
            const double rangeRatio = newRange / mRange;

            double3 pickedPoint;
            if (input.viewportWidth >= 1.0f && input.viewportHeight >= 1.0f
                && pickSurfacePoint(computeFrame(), input, tanHalfFovX, pickedPoint))
            {
                const Ellipsoid ellipsoid = Ellipsoid::wgs84();
                const double3 target = geoToEcef(ellipsoid, GeoCoord{ mLongitudeDeg, mLatitudeDeg, mTargetHeight });
                const GeoCoord newTarget = ecefToGeo(ellipsoid, target + (pickedPoint - target) * (1.0 - rangeRatio));
                mLongitudeDeg = newTarget.longitude;
                mLatitudeDeg = std::clamp(newTarget.latitude, -kMaxLatitudeDeg, kMaxLatitudeDeg);
                mTargetHeight = newTarget.height;
            }
            mRange = newRange;
            dirty = true;
        }

        if (!dirty && computeFrame().clearanceLift > 0.0)
            dirty = true;

        if (dirty)
        {
            mTargetHeight += computeFrame().clearanceLift;
            applyToCamera(camera);
        }
    }
}
