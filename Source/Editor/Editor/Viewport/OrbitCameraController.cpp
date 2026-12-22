#include "OrbitCameraController.h"
#include "EditorCamera.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace hyp::ed
{
    namespace
    {
        constexpr int kMouseButtonLeft = 0;
        constexpr int kMouseButtonMiddle = 2;
        constexpr float3 kWorldUp(0.0f, 0.0f, 1.0f);

        // 数值与 FlyCameraController 的鼠标灵敏度一致
        constexpr float kRotateDegreesPerPixel = 0.15f;
        constexpr float kMaxPitch = 89.0f;

        // 每格滚轮把距离缩放 10%, 与 FlyCameraController 调速的每格步长一致
        constexpr float kZoomInFactor = 0.9f;
        constexpr float kZoomOutFactor = 1.1f;
    }

    void OrbitCameraController::onTick(EditorCamera& camera, Scene&, const ViewportInput& input, float)
    {
        if (input.hovered)
        {
            if (input.mousePressed[kMouseButtonLeft])
                mButtonCaptured[kMouseButtonLeft] = true;
            if (input.mousePressed[kMouseButtonMiddle])
                mButtonCaptured[kMouseButtonMiddle] = true;
        }
        if (!input.mouseDown[kMouseButtonLeft])
            mButtonCaptured[kMouseButtonLeft] = false;
        if (!input.mouseDown[kMouseButtonMiddle])
            mButtonCaptured[kMouseButtonMiddle] = false;

        bool dragged = input.mouseDeltaX != 0.0f || input.mouseDeltaY != 0.0f;
        if (mButtonCaptured[kMouseButtonLeft] && dragged)
        {
            mYaw -= input.mouseDeltaX * kRotateDegreesPerPixel;
            mPitch = std::clamp(mPitch - input.mouseDeltaY * kRotateDegreesPerPixel, -kMaxPitch, kMaxPitch);
            mDirty = true;
        }

        float yawRad = glm::radians(mYaw);
        float pitchRad = glm::radians(mPitch);
        float cosPitch = std::cos(pitchRad);
        float3 forward = glm::normalize(float3(
            -std::sin(yawRad) * cosPitch,
            std::cos(yawRad) * cosPitch,
            std::sin(pitchRad)
        ));

        if (mButtonCaptured[kMouseButtonMiddle] && dragged && input.viewportHeight > 0.0f)
        {
            float3 right = glm::normalize(glm::cross(forward, kWorldUp));
            float3 up = glm::cross(right, forward);
            float worldPerPixel = 2.0f * mDistance * std::tan(glm::radians(camera.getFov()) * 0.5f) / input.viewportHeight;
            mTarget += double3(-right * input.mouseDeltaX + up * input.mouseDeltaY) * double(worldPerPixel);
            mDirty = true;
        }

        if (input.hovered && input.scrollY != 0.0f)
        {
            float factor = std::pow(input.scrollY > 0.0f ? kZoomInFactor : kZoomOutFactor, std::abs(input.scrollY));
            mDistance = std::max(mDistance * factor, camera.getNearPlane());
            mDirty = true;
        }

        if (!mDirty)
            return;
        mDirty = false;

        camera.setOrientation(forward, kWorldUp);
        camera.setPosition(mTarget - double3(forward) * double(mDistance));
    }
}
