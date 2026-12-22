#pragma once
#include <Core/Math/Quaternion.h>
#include "CameraController.h"

#include <Core/Common/Guid.h>
#include <Core/Math/Vector.h>

#include <memory>
#include <optional>

namespace hyp
{
    class GlobeRenderer;
}

namespace hyp::ed
{
    // 世界坐标按 WGS84 ECEF(米)解释, 即 GlobeRenderer 实体变换为单位阵时的坐标系
    class GlobeCameraController : public ICameraController
    {
    public:
        float getMoveSpeed() const noexcept override;

        void setMoveSpeed(float speed) noexcept override;

    protected:
        void onTick(EditorCamera& camera, Scene& scene, const ViewportInput& input, float deltaTime) override;

        // 把支点换成 center, 保持姿态在支点东北天坐标系里不变, 使相机在 distance 米外看着它; 沿球面平滑过渡,
        // 相机相对地平线的滚转和俯仰全程不变。相机当前位姿无法同步成轨道状态(视线没有指向地球)时退回基类的平移
        void beginFocus(EditorCamera& camera, const double3& center, double distance) override;

        void applyFocus(EditorCamera& camera, double progress) override;

    private:
        static constexpr double kDefaultMoveSpeed = 100.0;

        struct Frame
        {
            double3 position;
            double3 forward;
            double3 right;
            double3 up;
            double clearanceLift;
        };

        // 回调和控制器共享, 控制器销毁后回调仍能安全写入
        struct GroundQuery
        {
            bool inFlight = false;
            bool hasResult = false;
            // 目标位置被外部改写后自增, 此前发出的查询结果作废
            uint32_t epoch = 0;
            double cameraGround = 0.0;
            double targetGround = 0.0;
        };

        // 聚焦动画的起止状态(都是轨道状态: 支点经纬高、距离、支点到相机的方向), 姿态在动画中保持不变
        struct FocusPose
        {
            double longitudeDeg;
            double latitudeDeg;
            double targetHeight;
            double range;
            double3 orbitDirection;
        };

        struct FocusAnimation
        {
            FocusPose from;
            FocusPose to;
        };

        Frame computeFrame() const;

        bool syncFromCamera(const EditorCamera& camera);

        // 从完整位姿同步轨道状态；视线未命中椭球时保持原状。
        bool syncFromPose(const double3& origin, const double3& forward, const double3& up);

        // 从相机右轴确定地面移动航向，正俯视时仍有定义。
        double getViewHeadingRadians() const;

        // 只更换旋转支点，保持相机位置和完整姿态。
        bool bindTargetToPoint(const double3& point);

        // 在支点局部坐标系中同步旋转位置偏移和姿态。
        void rotateAroundTarget(double yawRadians, double pitchRadians);

        void applyToCamera(EditorCamera& camera);

        GlobeRenderer* findGlobeRenderer(Scene& scene, double deltaTime);

        void updateGroundHeights(Scene& scene, double deltaTime);

        // 光标像素位置发出的射线与目标处地面的交点, distance 以米计
        bool intersectCursorRay(
            const Frame& frame, double2 cursorPixels, double2 viewportSize, double tanHalfFovX, double3& outDirection, double& outDistance) const;

        bool pickSurfacePoint(const Frame& frame, const ViewportInput& input, double tanHalfFovX, double3& outPoint) const;

        void moveTargetOnGround(double metersEast, double metersNorth);

        void stepMoveVelocity(const double3& acceleration, double deltaTime, double speedScale);

    private:
        bool mInitialized = false;
        bool mWasLookActive = false;
        bool mJustActivatedLastFrame = false;
        bool mButtonCaptured[2] = { false, false };

        double3 mLastPosition = double3(0.0);
        float3 mLastForward = float3(0.0f);
        float3 mLastUp = float3(0.0f);

        // x: 向右, y: 沿航向向前, z: 沿大地测量向上(改变 mTargetHeight), 单位米/秒
        double3 mMoveVelocity = double3(0.0);
        double mMoveSpeed = kDefaultMoveSpeed;

        bool mRotateWasActive = false;

        // 为空表示这次聚焦退回基类的平移
        std::optional<FocusAnimation> mFocusAnimation;

        bool mPanWasActive = false;
        // 左键按下瞬间的光标像素位置, 光标被捕获后的位置不可用
        double2 mPanCursor = double2(0.0);

        double mLongitudeDeg = 116.0;
        double mLatitudeDeg = 30.0;
        double mTargetHeight = 0.0;
        double mRange = 2.2e7;
        // 相机姿态位于支点的东、北、上坐标系中；相机本地前向为 -Z，上向为 +Y。
        glm::dquat mOrientation = glm::angleAxis(glm::radians(1.0), double3(1.0, 0.0, 0.0));
        // 支点到相机的单位方向，与姿态独立，允许支点偏离屏幕中心。
        double3 mOrbitDirection = mOrientation * double3(0.0, 0.0, 1.0);

        Guid mGlobeRendererGuid;
        double mGlobeRescanTimer = 0.0;
        std::shared_ptr<GroundQuery> mGroundQuery = std::make_shared<GroundQuery>();
        double mCameraGroundHeight = 0.0;
        double mTargetGroundHeight = 0.0;
    };
}
