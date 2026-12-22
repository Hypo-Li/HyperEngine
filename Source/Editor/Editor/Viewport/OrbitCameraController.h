#pragma once
#include "CameraController.h"

#include <Core/Math/Vector.h>

namespace hyp::ed
{
    // 围绕一个目标点旋转的相机: 左键拖拽旋转, 中键拖拽平移目标点, 滚轮缩放(改变到目标点的距离)。
    // 没有 WASD 移动, 所以 getMoveSpeed()/setMoveSpeed() 没有实际含义。
    class OrbitCameraController : public ICameraController
    {
    public:
        float getMoveSpeed() const noexcept override
        {
            return 0.0f;
        }

        void setMoveSpeed(float) noexcept override
        {
        }

        void setTarget(const double3& target, float distance) noexcept
        {
            mTarget = target;
            mDistance = distance;
            mDirty = true;
        }

    protected:
        void onTick(EditorCamera& camera, Scene& scene, const ViewportInput& input, float deltaTime) override;

    private:
        double3 mTarget = double3(0.0);
        float mDistance = 1.0f;
        float mYaw = 0.0f;
        float mPitch = 0.0f;
        bool mDirty = true;
        bool mButtonCaptured[3] = { false, false, false };
    };
}
