#pragma once
#include "EditorCamera.h"

#include <Core/Math/Vector.h>
#include <Core/Reflection/Reflection.h>

#include <algorithm>
#include <cstdint>

namespace hyp
{
    class Scene;
}

namespace hyp::ed
{
    class EditorCamera;

    enum class CameraControllerType : uint8_t
    {
        Fly,
        Globe,
        Orbit
    };

    // SceneViewport 每帧从 ImGui::GetIO() 采集的原始输入快照——除 hovered 本身外, 其它字段
    // 都是无条件采集的原始按键/鼠标状态, 要不要用由具体 ICameraController 自己按 hovered/
    // 是否已经按住鼠标键(比如 FlyCameraController::lookActive)去决定, 不在这一层过滤。用
    // ImGui 自己的输入状态而不是引擎 InputSystem 的事件队列/PlayerInput 动作映射——后者是
    // 为游戏输入设计的, 编辑器视口只是"这块 ImGui::Image 被 hover 时读一下鼠标键盘", 没有
    // 必要额外走一条事件队列。
    struct ViewportInput
    {
        bool hovered = false;
        float mouseDeltaX = 0.0f;
        float mouseDeltaY = 0.0f;
        float scrollY = 0.0f;
        float cursorX = 0.0f; // 相对视口左上角的像素坐标
        float cursorY = 0.0f;
        float viewportWidth = 0.0f;
        float viewportHeight = 0.0f;
        bool mousePressed[3] = { false, false, false }; // 本帧刚按下: Left, Right, Middle
        bool mouseDown[3] = { false, false, false }; // Left, Right, Middle
        bool moveForward = false;
        bool moveBackward = false;
        bool moveLeft = false;
        bool moveRight = false;
        bool moveUp = false;
        bool moveDown = false;
    };

    // EditorCamera 只是位姿/投影参数和渲染资源的持有者, 不含任何输入解释逻辑——不同的
    // 控制方式(飞行/环绕/后续可能的轨迹回放等)各自实现一份 ICameraController, 和
    // EditorCamera 自由组合, 而不是把控制逻辑焊死在相机类里。
    class ICameraController
    {
    public:
        virtual ~ICameraController() = default;

        // 视口每帧只调这一个入口: 先推进聚焦动画, 再交给子类处理输入
        void tick(EditorCamera& camera, Scene& scene, const ViewportInput& input, float deltaTime)
        {
            updateFocus(camera, input, deltaTime);
            onTick(camera, scene, input, deltaTime);
        }

        // WASDQE 移动的稳态速度, 单位米/秒
        virtual float getMoveSpeed() const noexcept = 0;

        virtual void setMoveSpeed(float speed) noexcept = 0;

        // 让相机用约 kFocusDuration 秒飞到能在 distance 米外看着 center 的位置。具体怎么飞由 beginFocus / applyFocus 决定
        void focusOn(EditorCamera& camera, const double3& center, double distance)
        {
            beginFocus(camera, center, distance);
            mFocusActive = true;
            mFocusElapsed = 0.0f;
        }

    protected:
        virtual void onTick(EditorCamera& camera, Scene& scene, const ViewportInput& input, float deltaTime) = 0;

        // 聚焦开始时调用一次。默认沿当前视线平移相机: 终点是 center 沿视线退后 distance。
        // 平面坐标系里这就是对的; 球面上平移会让相机相对地平线的姿态改变, 球面控制器要覆盖这两个函数
        virtual void beginFocus(EditorCamera& camera, const double3& center, double distance)
        {
            mFocusFrom = camera.getPosition();
            mFocusTo = center - double3(camera.getForward()) * distance;
        }

        // progress 是缓动后的进度, 0 是起点, 1 是终点
        virtual void applyFocus(EditorCamera& camera, double progress)
        {
            camera.setPosition(glm::mix(mFocusFrom, mFocusTo, progress));
        }

    private:
        // 推进聚焦动画; 这一帧鼠标左键或右键刚按下就取消(用户要自己操作了)
        void updateFocus(EditorCamera& camera, const ViewportInput& input, float deltaTime)
        {
            if (!mFocusActive)
                return;

            if (input.hovered && (input.mousePressed[0] || input.mousePressed[1]))
            {
                mFocusActive = false;
                return;
            }

            mFocusElapsed += deltaTime;
            const double t = std::min(static_cast<double>(mFocusElapsed / kFocusDuration), 1.0);
            applyFocus(camera, 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t));
            if (t >= 1.0)
                mFocusActive = false;
        }

        static constexpr float kFocusDuration = 0.2f;

        bool mFocusActive = false;
        float mFocusElapsed = 0.0f;
        double3 mFocusFrom = double3(0.0);
        double3 mFocusTo = double3(0.0);
    };
}

namespace hyp
{
    template <> Type* Reflection::createType<ed::CameraControllerType>();
}
