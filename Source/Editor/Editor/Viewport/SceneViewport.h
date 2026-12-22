#pragma once
#include "EditorCamera.h"
#include "CameraController.h"
#include "Gizmo.h"

#include <HypImGui/ImGuiTextureHandle.h>

#include <Core/Common/Guid.h>
#include <Core/Math/Box.h>
#include <Core/Math/Sphere.h>
#include <Core/Object/GarbageCollector.h>

#include <imgui.h>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <unordered_set>
#include <vector>

namespace hyp
{
    class Scene;
    class Component;
    class Class;
}

namespace hyp::ed
{
    // requestPick() 的结果——component 为空表示没点中任何东西, 或者对应对象在 GPU 回读结果
    // 回来之前已经被销毁, 两种情况都不当错误处理。
    struct PickResult
    {
        Component* component = nullptr;
        // 含义随 component 的类型而定, 见 HitTestResult::subIndex; 只有 component 非空时才有意义
        uint32_t subIndex = 0;
        // 命中点的世界坐标, 没点中任何东西(或点中的是没有深度意义的可视化条目)时为空
        std::optional<double3> worldPosition;
        // 鼠标像素对应的世界射线, 没命中时调用方用它在相机前方取点
        double3 rayOrigin = double3(0.0);
        float3 rayDirection = float3(0.0f, 0.0f, -1.0f);
        // 鼠标松开那一刻的修饰键, 回读结果到达时键盘状态已经变了。
        bool shift = false;
        bool ctrl = false;
    };
    enum class GizmoKeyScheme : uint32_t
    {
        WER,
        GRS
    };

    // 一个视口 = 一个 EditorCamera + 一个 ICameraController + 一张私有的 RenderTarget +
    // 桥接到 ImGui::Image() 的纹理句柄。SceneView 窗口按需持有多个 SceneViewport 实现
    // 分屏, 而不是把 EditorWindow 本身拆成多个实例。
    class SceneViewport
    {
    public:
        // renderTargetName 在渲染图里要求全局唯一(它就是 RenderTarget 的名字, 也是
        // view.getFinalRTName() 用来在 blackboard 里查找导入纹理的 key)
        explicit SceneViewport(HString renderTargetName, CameraControllerType controllerType = CameraControllerType::Fly);

        ~SceneViewport();

        ICameraController* getController() noexcept
        {
            return mController.get();
        }

        void setController(std::unique_ptr<ICameraController> controller) noexcept
        {
            mController = std::move(controller);
        }

        // 拿到 PickResult 之后要做什么(比如更新 SceneSelection)完全由调用方决定——这个
        // viewport 自己不知道"选中"是什么意思, 只负责"点了一下, 这是点中的东西"这一件事。
        // 请求发起到 callback 真正被调用之间隔着好几帧的 GPU 回读延迟, 不是同步返回。
        void setPickCallback(std::function<void(PickResult)> callback) noexcept
        {
            mPickCallback = std::move(callback);
        }

        // scene 为 nullptr 表示还没有可用场景(比如还没打开工程), 此时视口只清屏, 不渲染任何内容。
        // availSize 是这个视口在 ImGui 里可用的像素尺寸(不含 padding), 由 SceneView 布局决定——
        // 每次都先 resize() 到这个尺寸, 再决定要不要 attach 到新的 scene, 保证 EditorCamera 第一次
        // 创建 CameraProxy 时用的就是真实尺寸, 不会出现"先以占位的 1x1 建一次、同一帧内马上又
        // 改绑成真实尺寸"这种两步撞车——第一帧真实尺寸能提前拿到的话就没有必要制造这个中间状态。
        void draw(Scene* scene, ImVec2 availSize, float deltaTime);

        // 当前挂着的场景被销毁之前必须先调用, 否则相机的 CameraProxy 会比它所在的 SceneProxy 活得更久
        void detachCamera();

        EditorCamera& getCamera() noexcept
        {
            return mCamera;
        }

        void setVisualizationActive(bool active);

        void setOutlineOwners(std::unordered_set<Guid> owners) noexcept
        {
            mOutlineOwners = std::move(owners);
        }

        void setGizmoTransform(const double3& position, Quaternion rotation) noexcept
        {
            mGizmoTransform = std::make_pair(position, rotation);
        }

        void clearGizmo() noexcept
        {
            mGizmoTransform.reset();
        }

        // 拖拽怎么改场景由调用方决定, 视口只负责把鼠标射线换算成世界空间增量。
        // begin 的第二个参数在 Gizmo 处于 Globe 空间时是它的坐标系, 其他空间为空
        struct GizmoDragCallbacks
        {
            std::function<bool(GizmoMode, const GeoCoordSystem*)> begin;
            std::function<void(const GizmoDelta&)> update;
            std::function<void()> end;
            std::function<void()> cancel;
        };

        void setGizmoDragCallbacks(GizmoDragCallbacks callbacks) noexcept
        {
            mGizmoDragCallbacks = std::move(callbacks);
        }

        bool isGizmoDragActive() const noexcept
        {
            return mGizmoDragActive || mGizmo.isModalActive();
        }

        // 资源拖进视口的处理由调用方决定, 视口只负责接收拖放、做拾取和把结果交出去
        struct AssetDropHandler
        {
            std::function<bool(Class* rootClass)> accepts;
            std::function<void(Guid asset, Class* rootClass, PickResult pick)> drop;
        };

        void setAssetDropHandler(AssetDropHandler handler) noexcept
        {
            mAssetDropHandler = std::move(handler);
        }

        // localPixelPos 是这个 viewport 内部坐标系下的像素位置(左上角为原点)。callback 在 GPU 回读结果
        // 回来之后才被调用, 不是同步返回。
        void requestPick(int2 localPixelPos, int32_t radius, std::function<void(PickResult)> callback);

        void focusBounds(const Sphered& bounds);

    private:
        void releaseGameCursor();

        void resize(uint32_t width, uint32_t height);

        ViewportInput gatherInput(bool hovered, ImVec2 viewportMin) const;

        // Play 时把场景里"画到默认输出"的 Camera(getRenderTarget() == nullptr)临时改绑到
        // 这个视口自己的 RenderTarget 上, 让 gameplay 相机的画面能显示在编辑器视口里; 其余时候
        // (Stop/Pause)把它们停在 0 尺寸, 让位给 EditorCamera。只碰 CameraProxy, 不改
        // Camera 组件自己的反射字段。返回值: 场景里是否至少有一个这样的相机(proxy 已就绪)——
        // Play 时如果压根没有, EditorCamera 不该让位, 不然视口会直接黑屏。
        bool updateDefaultCameras(Scene* scene, bool playing);

        std::optional<GizmoContext> makeGizmoContext() const;

        void updateGizmoPass();

        void applyVisualizationMask();

        void beginGizmoModal(const GizmoContext& context, float2 pixel);
        void updateGizmoModal(const ViewportInput& input, const std::optional<GizmoContext>& context, float2 pixel, bool windowFocused);
        void drawGizmoModalOverlay(const std::optional<GizmoContext>& context, float2 pixel, ImVec2 viewportMin) const;

    private:
        EditorCamera mCamera;
        VisualizationMask mVisualizationSelection;
        bool mVisualizationActive = false;
        std::unique_ptr<ICameraController> mController;
        CameraControllerType mControllerType = CameraControllerType::Fly;
        Gizmo mGizmo;
        std::optional<std::pair<double3, Quaternion>> mGizmoTransform;
        // 左键从 gizmo 手柄上按下到松开之间为 true, 此期间拾取和相机控制器都看不到这次左键
        bool mGizmoButtonCaptured = false;
        bool mGizmoPassPublished = false;
        std::unordered_set<Guid> mOutlineOwners;
        bool mGizmoDragActive = false;
        GizmoKeyScheme mGizmoKeyScheme = GizmoKeyScheme::GRS;
        GizmoDragCallbacks mGizmoDragCallbacks;

        RenderTarget* mRenderTarget = nullptr;
        std::unique_ptr<GCScopeRoot> mRenderTargetRoot;
        std::shared_ptr<ImGuiTextureHandle> mTextureHandle = std::make_shared<ImGuiTextureHandle>();
        // mExtent: 当前请求的可见尺寸。mCapacityExtent: mRenderTarget 实际分配的纹理尺寸,
        // 恒 >= mExtent——只在 mExtent 超出当前容量时才重建 mRenderTarget(见 resize()
        // 的增长策略), 拖拽窗口途中的尺寸微调不再反复重建 GPU 资源, 只更新
        // EditorCamera::setViewportExtent() 和 ImGui::Image() 的 UV 子矩形。
        uint2 mExtent = uint2(1, 1);
        uint2 mCapacityExtent = uint2(1, 1);
        static constexpr float kCapacityGrowthFactor = 1.5f;
        Scene* mAttachedScene = nullptr;
        std::shared_ptr<void> mPickLifetime;

        // resize 时不在原地销毁重建旧 RenderTarget 的 TextureProxy, 而是整个换一个新
        // RenderTarget 对象, 把旧对象连同一个倒计时丢进这里, 延后几帧再真正释放引用——
        // 见 resize() 里的详细解释: ImGui 用来展示这张纹理的 VkDescriptorSet 摘除本身需要
        // 比 TextureProxy 常规的 kMaxFramesInFlight 更长的安全余量(逻辑线程可能领先渲染线程
        // 好几帧, 用旧 id 又画出好几份还没被消费的 ImDrawData), 旧 RenderTarget 的底层
        // TextureView 必须至少活得和这个 VkDescriptorSet 一样久, 不然会变成销毁一张还被
        // 某个 VkDescriptorSet/命令缓冲区引用着的纹理。
        std::vector<std::pair<std::unique_ptr<GCScopeRoot>, int>> mRetiringRenderTargets;
        // 旧 RenderTarget 的 TextureView 释放路径自带一份 kMaxFramesInFlight 延迟,与 ImGui
        // 描述符移除延迟(kMaxFramesInFlight + kMaxQueuedFrames)里的 kMaxFramesInFlight 抵消,
        // 真正需要额外覆盖的只有逻辑线程领先渲染线程的帧数。必须严格大于该值,否则 view 与
        // 描述符会落在同一延迟 tick、销毁顺序不再由帧号保证。
        static constexpr int kRetireFrameCount = kMaxQueuedFrames + 1;

        std::function<void(PickResult)> mPickCallback;
        AssetDropHandler mAssetDropHandler;
        // 左键从 hover 状态按下时为 true, 松开时清掉——不能靠"按下//松开两次 ImGui::GetMousePos()
        // 绝对坐标"判断有没有拖拽, 见 draw() 里的详细注释(FlyCameraController 按下就会
        // SetCursorCaptured() 切进 GLFW 的 disabled 光标模式)。
        bool mPickButtonCaptured = false;
        // 从点击游戏视口开始持续到 Esc/失焦/退出 Play, 期间 ImGui 的 NoMouse 会让悬停和窗口焦点都不可靠。
        bool mGameCursorCaptured = false;
        bool mGameOwnedViewport = false;
        // 按下瞬间的绝对坐标(那一帧光标还没被 controller 切进 disabled 模式, 真实有效),
        // 松开时没被判定为拖拽就拿它当点击坐标, 不用松开瞬间的坐标。
        ImVec2 mPickMouseDownPos = ImVec2(0.0f, 0.0f);
        // 按住期间每帧 mouseDelta 绝对值的累计——disabled 光标模式下唯一还可靠的位移信号,
        // 超过这个阈值就判定为拖拽(相机看向操作), 不触发 pick
        float mPickDragAccum = 0.0f;
    };
}
