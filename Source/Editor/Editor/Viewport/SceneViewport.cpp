#include "SceneViewport.h"
#include "FlyCameraController.h"
#include "GlobeCameraController.h"
#include "OrbitCameraController.h"
#include "../RenderPass/GizmoPass.h"
#include "../RenderPass/SelectionOutlinePass.h"

#include <Core/Reflection/Class.h>
#include <Core/Reflection/Enumeration.h>
#include <Engine/Context.h>
#include <Engine/Input/InputSystem.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Component/Camera/Camera.h>
#include <Engine/Component/Collider/MeshCollider.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Visualization/ComponentVisualizer.h>

#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <RenderBase/RenderFrontend.h>
#include <RenderBase/Proxy/TextureProxy.h>

#include <HypImGui/ImGuiAssetCombo.h>
#include <HypImGui/ImGuiDragCapture.h>
#include <HypImGui/ImGuiEnumWidgets.h>
#include <HypImGui/ImGuiFrontend.h>
#include <HypImGui/ImGuiInterpCurveEditor.h>

#include <imgui_internal.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <span>

namespace hyp::ed
{
    namespace
    {
        // ==== TEST WINDOW BEGIN: 精确设置 EditorCamera 位置/旋转/FOV、强制视口像素尺寸的调试
        // 小窗口, 整块删掉(这个 namespace 块 + draw() 里 applyForcedViewportSize() 那一行 +
        // 末尾的 drawEditorTestWindow() 调用)即可移除, 不影响其他代码。
        // FlyCameraController 只在实际拖拽时才写相机(见该文件), 空闲时不会覆盖这里设的值,
        // 所以不需要额外开关去互斥两者。

        // (0,0) 表示不强制, 跟随窗口实际可用尺寸——由测试窗口的按钮设置, 下一帧的
        // applyForcedViewportSize() 才会用上, 慢一帧对测试工具无所谓。
        ImVec2 gForcedViewportSize(0.0f, 0.0f);

        // 直接把渲染分辨率钉死成设定值, 不是去改 SceneView 这个 ImGui 窗口本身的大小——
        // 后者要考虑标题栏/Dock 边框的额外像素, 换算麻烦还不一定准。这样渲染出来的图永远是
        // 精确的目标像素数, 方便跟 UE 逐像素对比; 如果 SceneView 面板本身没那么大, ImGui 会
        // 自动出滚动条, 把面板拖大/浮动出来就能看到完整画面。
        ImVec2 applyForcedViewportSize(ImVec2 availSize)
        {
            if (gForcedViewportSize.x > 0.0f && gForcedViewportSize.y > 0.0f)
                return gForcedViewportSize;
            return availSize;
        }

        constexpr float kMoveSpeedUiMin = 1.0e-3f;
        constexpr float kMoveSpeedUiMax = 1.0e8f;

        void computeSceneTriangleStats(const Scene* scene, uint64_t& outTotalTriangles, uint64_t& outVgTriangles)
        {
            outTotalTriangles = 0;
            outVgTriangles = 0;
            if (!scene)
                return;

            for (const Entity* entity : scene->getEntities())
            {
                if (!entity || !entity->isEffectivelyVisible())
                    continue;

                for (const Component* component : entity->getAllComponents())
                {
                    if (!component || component->getState() != Component::State::Registered)
                        continue;

                    if (component->getClass()->isDerivedFrom(StaticMeshRenderer::staticClass()))
                    {
                        const auto* smr = static_cast<const StaticMeshRenderer*>(component);
                        const StaticMesh* mesh = smr->getMesh();
                        if (mesh && mesh->getLODCount() > 0)
                        {
                            const uint64_t tris = mesh->getLOD(0).indexCount / 3u;
                            outTotalTriangles += tris;
                            if (mesh->isVirtualGeometry())
                                outVgTriangles += tris;
                        }
                    }
                    else if (component->getClass()->isDerivedFrom(SkeletalMeshRenderer::staticClass()))
                    {
                        const auto* skr = static_cast<const SkeletalMeshRenderer*>(component);
                        const SkeletalMesh* mesh = skr->getMesh();
                        if (mesh && mesh->getLODCount() > 0)
                            outTotalTriangles += mesh->getLOD(0).indexCount / 3u;
                    }
                }
            }
        }

        void formatTriangleCount(uint64_t count, char* buf, size_t bufSize)
        {
            if (count >= 1'000'000'000ull)
                std::snprintf(buf, bufSize, "%.2f B", static_cast<double>(count) / 1.0e9);
            else if (count >= 1'000'000ull)
                std::snprintf(buf, bufSize, "%.2f M", static_cast<double>(count) / 1.0e6);
            else if (count >= 1'000ull)
                std::snprintf(buf, bufSize, "%.2f K", static_cast<double>(count) / 1.0e3);
            else
                std::snprintf(buf, bufSize, "%llu", static_cast<unsigned long long>(count));
        }

        bool drawEditorTestWindow(EditorCamera& camera, ICameraController* controller, Scene* scene, Gizmo& gizmo, GizmoKeyScheme& keyScheme, CameraControllerType& controllerType, VisualizationMask& visualizationMask)
        {
            bool visualizationMaskChanged = false;
            // 和 position 一样每帧都从相机当前状态反算, 不缓存——飞行相机转动视角时这里
            // 也要跟着刷新, 不然只有 position 实时、yaw/pitch/FOV 卡在上次窗口自己改过的值。
            float3 forward = camera.getForward();
            float pitch = glm::degrees(std::asin(std::clamp(forward.z, -1.0f, 1.0f)));
            float yaw = glm::degrees(std::atan2(-forward.x, forward.y));
            float fov = camera.getFov();

            if (ImGui::Begin("[Test] Camera & Viewport"))
            {
                const float framerate = ImGui::GetIO().Framerate;
                ImGui::Text("FPS: %.1f (%.2f ms)", framerate, 1000.0f / framerate);
                uint64_t totalTriangles = 0;
                uint64_t vgTriangles = 0;
                computeSceneTriangleStats(scene, totalTriangles, vgTriangles);
                char totalTriBuf[32];
                char vgTriBuf[32];
                formatTriangleCount(totalTriangles, totalTriBuf, sizeof(totalTriBuf));
                formatTriangleCount(vgTriangles, vgTriBuf, sizeof(vgTriBuf));
                ImGui::Text("Triangles: %s (VG: %s)", totalTriBuf, vgTriBuf);
                ImGui::Separator();

                bool disableCursorCapture = !IsCursorCaptureEnabled();
                if (ImGui::Checkbox("Disable Cursor Capture (Remote Desktop)", &disableCursorCapture))
                {
                    SetCursorCaptureEnabled(!disableCursorCapture);
                    if (disableCursorCapture)
                        SetCursorCaptured(Context::get().getInputSystem().getWindow(), false);
                }

                ImGui::TextUnformatted("Camera Controller");
                ImGui::SameLine();
                EnumCombo("##CameraController", &controllerType);

                if (controller)
                {
                    float moveSpeed = controller->getMoveSpeed();
                    if (ImGui::DragFloat("Move Speed", &moveSpeed, 1.0f, kMoveSpeedUiMin, kMoveSpeedUiMax, "%.3f", ImGuiSliderFlags_Logarithmic))
                        controller->setMoveSpeed(moveSpeed);
                }

                static const char* kGizmoModeNames[] = { "Translate", "Rotate", "Scale" };
                int gizmoMode = static_cast<int>(gizmo.getMode());
                if (ImGui::Combo("Gizmo Mode", &gizmoMode, kGizmoModeNames, IM_ARRAYSIZE(kGizmoModeNames)))
                    gizmo.setMode(static_cast<GizmoMode>(gizmoMode));

                static const char* kGizmoSpaceNames[] = { "World", "Local", "Globe" };
                int gizmoSpace = static_cast<int>(gizmo.getSpace());
                if (ImGui::Combo("Gizmo Space", &gizmoSpace, kGizmoSpaceNames, IM_ARRAYSIZE(kGizmoSpaceNames)))
                    gizmo.setSpace(static_cast<GizmoSpace>(gizmoSpace));

                if (gizmo.getSpace() == GizmoSpace::Globe)
                {
                    GeoCoordSystem globe = gizmo.getGeoCoordSystem();
                    bool changed = false;
                    changed |= ImGui::DragScalar("Globe Semi-Major Axis", ImGuiDataType_Double, &globe.ellipsoid.semiMajorAxis, 1.0f, nullptr, nullptr, "%.3f");
                    changed |= ImGui::DragScalar("Globe Flattening", ImGuiDataType_Double, &globe.ellipsoid.flattening, 1.0e-6f, nullptr, nullptr, "%.9f");
                    changed |= ImGui::DragScalarN("Globe Origin", ImGuiDataType_Double, &globe.origin.x, 3, 1.0f, nullptr, nullptr, "%.3f");
                    changed |= ImGui::DragFloat4("Globe Rotation (w x y z)", &globe.rotation.w, 0.01f);
                    changed |= ImGui::DragFloat("Globe Scale", &globe.scale, 0.001f, 1.0e-6f, 1.0e6f, "%.3f");
                    if (changed)
                    {
                        globe.rotation = glm::normalize(globe.rotation);
                        if (globe.isValid())
                            gizmo.setGeoCoordSystem(globe);
                    }
                }

                static const char* kGizmoKeySchemeNames[] = { "W / E / R", "G / R / S" };
                int gizmoKeyScheme = static_cast<int>(keyScheme);
                if (ImGui::Combo("Gizmo Keys", &gizmoKeyScheme, kGizmoKeySchemeNames, IM_ARRAYSIZE(kGizmoKeySchemeNames)))
                    keyScheme = static_cast<GizmoKeyScheme>(gizmoKeyScheme);
                ImGui::Separator();

                double3 position = camera.getPosition();
                bool changed = false;
                changed |= ImGui::InputDouble("Position X", &position.x);
                changed |= ImGui::InputDouble("Position Y", &position.y);
                changed |= ImGui::InputDouble("Position Z", &position.z);
                changed |= ImGui::DragFloat("Yaw", &yaw, 0.1f);
                changed |= ImGui::DragFloat("Pitch", &pitch, 0.1f, -89.0f, 89.0f);
                changed |= ImGui::DragFloat("FOV", &fov, 0.1f, 1.0f, 179.0f);

                if (changed)
                {
                    float yawRad = glm::radians(yaw);
                    float pitchRad = glm::radians(pitch);
                    float cosPitch = std::cos(pitchRad);
                    float3 forward = glm::normalize(float3(
                        -std::sin(yawRad) * cosPitch,
                        std::cos(yawRad) * cosPitch,
                        std::sin(pitchRad)));
                    camera.setOrientation(forward, float3(0.0f, 0.0f, 1.0f));
                    camera.setPosition(position);
                    camera.setPerspective(fov, camera.getNearPlane(), camera.getFarPlane());
                }

                if (ImGui::CollapsingHeader("Exposure Compensation Curve (Test)"))
                {
                    ImGui::TextDisabled("Scene EV100 -> additional exposure compensation (EV)");
                    PostProcessSettings postProcessSettings = camera.getPostProcessSettings();
                    ExposureSettings& exposure = postProcessSettings.exposure;
                    bool postProcessChanged = ImGui::Checkbox(
                        "Enable curve compensation", &exposure.useExposureCompensationCurve);
                    InterpCurveEditorOptions curveOptions;
                    curveOptions.inputMin = exposure.histogramMinEV100;
                    curveOptions.inputMax = exposure.histogramMaxEV100;
                    curveOptions.outputMin = -4.0f;
                    curveOptions.outputMax = 4.0f;
                    postProcessChanged |= InterpCurveEditor(
                        "Exposure Compensation", exposure.exposureCompensationCurve, curveOptions);
                    if (postProcessChanged)
                        camera.setPostProcessSettings(postProcessSettings);
                }

                ImGui::Separator();
                static int forcedWidth = 1920;
                static int forcedHeight = 1080;
                ImGui::InputInt("Width", &forcedWidth);
                ImGui::InputInt("Height", &forcedHeight);
                if (ImGui::Button("Apply"))
                    gForcedViewportSize = ImVec2(
                        static_cast<float>(std::max(forcedWidth, 1)),
                        static_cast<float>(std::max(forcedHeight, 1)));
                ImGui::SameLine();
                if (ImGui::Button("Clear"))
                    gForcedViewportSize = ImVec2(0.0f, 0.0f);

                if (scene)
                {
                    ImGui::Separator();
                    bool lumenEnabled = scene->isLumenEnabled();
                    if (ImGui::Checkbox("Lumen Enabled", &lumenEnabled))
                        scene->setLumenEnabled(lumenEnabled);

                    // 顺序跟 hyp::SceneVisualizeMode 的枚举值一一对应。中间 14 项只在 Lumen
                    // Enabled 时才生效(见 RenderPipeline.cpp 的分派), 后五项(屏幕空间追踪/
                    // 屏幕探针调试)跟这个开关完全无关, 一直生效
                    static const char* kSceneVisualizeModeNames[] = {
                        "None", "Geometry Normal", "Albedo", "Normal", "Emissive", "Card Weights", "Direct Lighting", "Indirect Lighting", "Final Lighting",
                        "Atlas Albedo", "Atlas Normal", "Atlas Depth", "Atlas Direct Lighting", "Atlas Indirect Lighting", "Atlas Final Lighting",
                        "Screen Trace Hit State", "Screen Trace Radiance", "Screen Probe Placement", "Screen Probe Radiance", "Screen Probe Irradiance",
                        "Screen Probe BRDF PDF", "Virtual Geometry Meshlet", "Virtual Geometry Triangle", "Virtual Geometry LOD Error"
                    };
                    int sceneVisualizeMode = static_cast<int>(scene->getSceneVisualizeMode());
                    if (ImGui::Combo("Visualize", &sceneVisualizeMode, kSceneVisualizeModeNames, IM_ARRAYSIZE(kSceneVisualizeModeNames)))
                        scene->setSceneVisualizeMode(static_cast<SceneVisualizeMode>(sceneVisualizeMode));

                    // 跟上面的 Combo 正交: 除了 Atlas 系列(不追踪, 这个开关对它们没有效果),
                    // 其余每一项命中着色都能在这两种追踪方式之间切换
                    bool useMeshDistanceField = scene->getUseMeshDistanceField();
                    if (ImGui::Checkbox("Use Mesh Distance Field (MDF)", &useMeshDistanceField))
                        scene->setUseMeshDistanceField(useMeshDistanceField);

                    bool disableScreenTrace = scene->getDisableScreenTrace();
                    if (ImGui::Checkbox("Disable Screen Trace", &disableScreenTrace))
                        scene->setDisableScreenTrace(disableScreenTrace);
                }

                ImGui::Separator();
                if (ImGui::CollapsingHeader("Component Visualization"))
                {
                    if (ImGui::Button("All"))
                    {
                        visualizationMask.set();
                        visualizationMaskChanged = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("None"))
                    {
                        visualizationMask.reset();
                        visualizationMaskChanged = true;
                    }

                    const std::span<Class* const> classes = ComponentVisualizerRegistry::get().getRegisteredClasses();
                    for (size_t i = 0; i < classes.size(); ++i)
                    {
                        bool shown = visualizationMask.test(i);
                        if (ImGui::Checkbox(classes[i]->getDisplayName().toCString(), &shown))
                        {
                            visualizationMask.set(i, shown);
                            visualizationMaskChanged = true;
                        }
                    }
                }
            }
            ImGui::End();
            return visualizationMaskChanged;
        }
        // ==== TEST WINDOW END ====

        std::unique_ptr<ICameraController> makeController(CameraControllerType type)
        {
            switch (type)
            {
            case CameraControllerType::Globe:
                return std::make_unique<GlobeCameraController>();
            case CameraControllerType::Orbit:
                return std::make_unique<OrbitCameraController>();
            case CameraControllerType::Fly:
            default:
                return std::make_unique<FlyCameraController>();
            }
        }

        // 按下到松开期间鼠标累计移动量不超过这个值才算点击并发起拾取, 超过则视为拖拽(旋转/平移相机)
        static constexpr float kPickDragThresholdPixels = 4.0f;
        // 细线/小物体在屏幕上覆盖的像素太少, 精确点到很难, 所以认点击点周围这个半径内离点击点最近的命中
        static constexpr int32_t kPickToleranceRadiusPixels = 4;
        // 拖放资产决定落到哪个物体上, 半径比点击拾取小, 避免材质/动画落到旁边的物体上
        static constexpr int32_t kDropPickToleranceRadiusPixels = 2;
    }

    SceneViewport::SceneViewport(HString renderTargetName, CameraControllerType controllerType) :
        mController(makeController(controllerType)),
        mControllerType(controllerType)
    {
        mRenderTarget = createObject<RenderTarget>(nullptr);
        mRenderTargetRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mRenderTarget);
        mRenderTarget->setName(renderTargetName);
        mRenderTarget->setFormat(PixelFormat::RGBA8_UNORM);
        mRenderTarget->setSize(mExtent.x, mExtent.y);

        mCamera.setRenderTarget(mRenderTarget, mCapacityExtent);
        mCamera.setPosition(double3(0.0, -4.0, 1.5));
        mCamera.setOrientation(float3(0.0f, 1.0f, 0.0f), float3(0.0f, 0.0f, 1.0f));
        mCamera.setPerspective(90.0f, 0.01f, 0.0f);

        mVisualizationSelection.set();
        if (std::optional<uint8_t> meshColliderIndex = ComponentVisualizerRegistry::get().getVisualizerIndex(MeshCollider::staticClass()))
            mVisualizationSelection.reset(*meshColliderIndex);
    }

    SceneViewport::~SceneViewport()
    {
        mPickLifetime.reset();
        releaseGameCursor();
    }

    void SceneViewport::releaseGameCursor()
    {
        if (!mGameCursorCaptured)
            return;

        SetCursorCaptured(Context::get().getInputSystem().getWindow(), false);
        mGameCursorCaptured = false;
    }

    void SceneViewport::setVisualizationActive(bool active)
    {
        if (mVisualizationActive == active)
            return;

        mVisualizationActive = active;
        applyVisualizationMask();
    }

    void SceneViewport::applyVisualizationMask()
    {
        mCamera.setVisualizationMask(mVisualizationActive ? mVisualizationSelection : VisualizationMask());
    }

    void SceneViewport::resize(uint32_t width, uint32_t height)
    {
        width = std::max(width, 1u);
        height = std::max(height, 1u);
        if (mExtent.x == width && mExtent.y == height)
            return;

        mExtent = uint2(width, height);

        if (mExtent.x <= mCapacityExtent.x && mExtent.y <= mCapacityExtent.y)
        {
            // 请求尺寸没有超出当前已分配的容量纹理——只挪动相机的可见视口矩形
            // (EditorCamera::setViewportExtent() 更新 outputRect), 不碰 mRenderTarget/
            // TextureProxy, 避免拖拽窗口时每帧都创建/销毁一次离屏纹理。
            mCamera.setViewportExtent(mExtent);
            return;
        }

        // 容量不够, 需要重新分配一张更大的纹理。按 kCapacityGrowthFactor 多留一些余量,
        // 而不是精确按这次请求的尺寸分配, 减少继续拖大过程中再次触发重建的次数。
        mCapacityExtent = uint2(
            std::max(mExtent.x, static_cast<uint32_t>(mCapacityExtent.x * kCapacityGrowthFactor)),
            std::max(mExtent.y, static_cast<uint32_t>(mCapacityExtent.y * kCapacityGrowthFactor))
        );

        // 摘除旧 ImGui 描述符要先入队, 再丢弃旧 RenderTarget——具体原因见 reset() 和
        // mRetiringRenderTargets 的注释。
        Context::get().getRenderFrontend().enqueueLambda(
            [textureHandle = mTextureHandle](FrameContext&)
            {
                textureHandle->reset();
            }
        );

        // 不在原地 resize 旧 RenderTarget(销毁重建同一个 TextureProxy handle), 而是整个
        // 换一张新的——旧对象连同一个倒计时放进 mRetiringRenderTargets, 按自己的节奏
        // 再活几帧才真正释放引用, 见该成员的类声明注释。
        HString renderTargetName = mRenderTarget->getName();
        mRetiringRenderTargets.emplace_back(std::move(mRenderTargetRoot), kRetireFrameCount);

        mRenderTarget = createObject<RenderTarget>(nullptr);
        mRenderTargetRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mRenderTarget);
        mRenderTarget->setName(renderTargetName);
        mRenderTarget->setFormat(PixelFormat::RGBA8_UNORM);
        mRenderTarget->setSize(mCapacityExtent.x, mCapacityExtent.y);

        TextureProxyHandle proxyHandle = mRenderTarget->getOrCreateTextureProxy();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle, textureHandle = mTextureHandle](FrameContext& context)
            {
                TextureProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                textureHandle->update(proxy->getTextureView());
            }
        );

        mCamera.setRenderTarget(mRenderTarget, mCapacityExtent);
        mCamera.setViewportExtent(mExtent);
    }

    void SceneViewport::detachCamera()
    {
        mPickLifetime.reset();
        if (mGizmoDragActive || mGizmo.isModalActive())
        {
            mGizmoDragCallbacks.cancel();
            if (mGizmoDragActive)
                mGizmo.endDrag();
            if (mGizmo.isModalActive())
                mGizmo.endModal();
            mGizmoDragActive = false;
        }
        releaseGameCursor();
        mCamera.attachToScene(nullptr);
        mAttachedScene = nullptr;
    }

    void SceneViewport::updateGizmoPass()
    {
        if (!mAttachedScene)
            return;

        std::shared_ptr<const std::vector<GizmoSolid>> solids;
        if (std::optional<GizmoContext> context = makeGizmoContext())
            solids = std::make_shared<const std::vector<GizmoSolid>>(mGizmo.build(*context));

        CustomVisualizationPass pass;
        if (!mOutlineOwners.empty() || (solids && !solids->empty()))
        {
            auto owners = std::make_shared<const std::unordered_set<Guid>>(mOutlineOwners);
            pass = [solids, owners](rg::RenderGraph& graph, RendererContext& renderer, const hyp::SceneView& view, const SceneProxy& scene, const RenderData& data)
            {
                SelectionOutlinePass::addToRenderGraph(graph, renderer, scene, view, data, *owners);
                if (solids && !solids->empty())
                    GizmoPass::addToRenderGraph(graph, renderer, view.getViewId(), view.getViewport(), *solids);
            };
        }

        if (!pass && !mGizmoPassPublished)
            return;

        mGizmoPassPublished = static_cast<bool>(pass);
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mCamera.getProxyHandle(), pass = std::move(pass)](FrameContext& frameContext) mutable
            {
                frameContext.getProxyManager().getProxy(proxyHandle)->setCustomVisualizationPass(std::move(pass));
            }
        );
    }

    std::optional<GizmoContext> SceneViewport::makeGizmoContext() const
    {
        if (!mAttachedScene || !mGizmoTransform)
            return std::nullopt;

        return GizmoContext{
            mGizmoTransform->first,
            mGizmoTransform->second,
            mCamera.getViewMatrix(),
            mCamera.getProjectionMatrix(),
            mExtent
        };
    }

    void SceneViewport::beginGizmoModal(const GizmoContext& context, float2 pixel)
    {
        if (!mGizmoDragCallbacks.begin || !mGizmo.beginModal(context, pixel))
            return;

        if (!mGizmoDragCallbacks.begin(mGizmo.getMode(), mGizmo.getSpace() == GizmoSpace::Globe ? &mGizmo.getGeoCoordSystem() : nullptr))
        {
            mGizmo.endModal();
            return;
        }

        if (std::optional<GizmoDelta> delta = mGizmo.updateModal(context, pixel))
            mGizmoDragCallbacks.update(*delta);
    }

    void SceneViewport::updateGizmoModal(const ViewportInput& input, const std::optional<GizmoContext>& context, float2 pixel, bool windowFocused)
    {
        if (!context || !windowFocused || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || input.mousePressed[1])
        {
            mGizmoDragCallbacks.cancel();
            mGizmo.endModal();
            return;
        }

        const ImGuiIO& io = ImGui::GetIO();
        if (!io.KeyCtrl)
        {
            static constexpr std::pair<ImGuiKey, char> kCharKeys[] = {
                { ImGuiKey_0, '0' }, { ImGuiKey_1, '1' }, { ImGuiKey_2, '2' }, { ImGuiKey_3, '3' }, { ImGuiKey_4, '4' },
                { ImGuiKey_5, '5' }, { ImGuiKey_6, '6' }, { ImGuiKey_7, '7' }, { ImGuiKey_8, '8' }, { ImGuiKey_9, '9' },
                { ImGuiKey_Keypad0, '0' }, { ImGuiKey_Keypad1, '1' }, { ImGuiKey_Keypad2, '2' }, { ImGuiKey_Keypad3, '3' }, { ImGuiKey_Keypad4, '4' },
                { ImGuiKey_Keypad5, '5' }, { ImGuiKey_Keypad6, '6' }, { ImGuiKey_Keypad7, '7' }, { ImGuiKey_Keypad8, '8' }, { ImGuiKey_Keypad9, '9' },
                { ImGuiKey_Period, '.' }, { ImGuiKey_KeypadDecimal, '.' },
                { ImGuiKey_Minus, '-' }, { ImGuiKey_KeypadSubtract, '-' }
            };
            for (const auto& [key, character] : kCharKeys)
            {
                if (ImGui::IsKeyPressed(key, false))
                    mGizmo.typeModalChar(character);
            }

            if (ImGui::IsKeyPressed(ImGuiKey_Backspace))
                mGizmo.eraseModalChar();

            if (ImGui::IsKeyPressed(ImGuiKey_X, false))
                mGizmo.toggleModalAxis(0, io.KeyShift);
            else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
                mGizmo.toggleModalAxis(1, io.KeyShift);
            else if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
                mGizmo.toggleModalAxis(2, io.KeyShift);
        }

        if (std::optional<GizmoDelta> delta = mGizmo.updateModal(*context, pixel))
            mGizmoDragCallbacks.update(*delta);

        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || input.mousePressed[0])
        {
            mGizmoDragCallbacks.end();
            mGizmo.endModal();
        }
    }

    void SceneViewport::drawGizmoModalOverlay(const std::optional<GizmoContext>& context, float2 pixel, ImVec2 viewportMin) const
    {
        constexpr float kPadding = 6.0f;
        constexpr float kMargin = 10.0f;
        constexpr float kLineThickness = 1.5f;
        constexpr float kDashLength = 6.0f;
        constexpr float kGapLength = 4.0f;

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        if (context)
        {
            for (const GizmoOverlayLine& line : mGizmo.buildModalOverlay(*context, pixel))
            {
                const ImVec2 start(viewportMin.x + line.start.x, viewportMin.y + line.start.y);
                const ImVec2 end(viewportMin.x + line.end.x, viewportMin.y + line.end.y);
                const ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(line.color.x, line.color.y, line.color.z, line.color.w));
                if (!line.dashed)
                {
                    drawList->AddLine(start, end, color, kLineThickness);
                    continue;
                }

                const float length = std::sqrt((end.x - start.x) * (end.x - start.x) + (end.y - start.y) * (end.y - start.y));
                if (length < 1e-3f)
                    continue;

                const ImVec2 unit((end.x - start.x) / length, (end.y - start.y) / length);
                for (float offset = 0.0f; offset < length; offset += kDashLength + kGapLength)
                {
                    const float dashEnd = std::min(offset + kDashLength, length);
                    drawList->AddLine(
                        ImVec2(start.x + unit.x * offset, start.y + unit.y * offset),
                        ImVec2(start.x + unit.x * dashEnd, start.y + unit.y * dashEnd),
                        color, kLineThickness
                    );
                }
            }
        }

        std::string text = mGizmo.getModalDescription();
        ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
        ImVec2 textMin(viewportMin.x + kMargin + kPadding, viewportMin.y + static_cast<float>(mExtent.y) - kMargin - kPadding - textSize.y);

        drawList->AddRectFilled(ImVec2(textMin.x - kPadding, textMin.y - kPadding), ImVec2(textMin.x + textSize.x + kPadding, textMin.y + textSize.y + kPadding), IM_COL32(0, 0, 0, 160), 3.0f);
        drawList->AddText(textMin, IM_COL32(255, 255, 255, 255), text.c_str());
    }

    void SceneViewport::draw(Scene* scene, ImVec2 availSize, float deltaTime)
    {
        for (auto& entry : mRetiringRenderTargets)
            --entry.second;
        std::erase_if(mRetiringRenderTargets, [](const auto& entry) { return entry.second <= 0; });

        availSize = applyForcedViewportSize(availSize); // TEST WINDOW: 见文件顶部, 删除时去掉这一行
        resize(static_cast<uint32_t>(availSize.x), static_cast<uint32_t>(availSize.y));

        bool playing = scene && scene->isPlaying();

        // 场景里得真有相机接过去画, EditorCamera 才需要让位——没有默认输出相机(比如
        // 场景压根没放相机)的话继续用 EditorCamera 兜底, 不然 Play 时视口直接黑屏,
        // 看起来像"动画没在播", 其实只是没人画
        bool hasDefaultCamera = scene && updateDefaultCameras(scene, playing);

        // Play 期间且确实有相机接管时才不再把 EditorCamera 挂到场景上——它和被
        // updateDefaultCameras() 改绑过来的 gameplay 相机会抢着往同一张 mRenderTarget 上画,
        // 见该函数注释。Pause 时重新挂回去(对应挂的是 Play 出来的那份场景, 不是编辑场景),
        // 场景冻结但相机能自由观察。
        Scene* desiredAttachedScene = (playing && hasDefaultCamera) ? nullptr : scene;
        if (desiredAttachedScene != mAttachedScene)
        {
            mPickLifetime.reset();
            mCamera.attachToScene(desiredAttachedScene);
            mAttachedScene = desiredAttachedScene;
        }

        ImTextureID textureId = mTextureHandle->get();
        if (textureId)
        {
            // 容量纹理可能比这次实际请求的可见尺寸大——只显示左上角 mExtent 对应的那一块,
            // 和 EditorCamera::computeOutputRect() 渲染进去的子矩形保持一致。
            ImVec2 uv1(
                static_cast<float>(mExtent.x) / static_cast<float>(mCapacityExtent.x),
                static_cast<float>(mExtent.y) / static_cast<float>(mCapacityExtent.y)
            );
            ImGui::Image(textureId, availSize, ImVec2(0.0f, 0.0f), uv1);
        }
        else
        {
            // 离屏纹理还没被渲染线程建出来(刚打开窗口的第一帧), 先画个占位方块, 避免
            // 布局跳动
            ImGui::Dummy(availSize);
        }

        bool hovered = ImGui::IsItemHovered();
        // 这一帧的 item rect 只在这里(以及下面读它的这一行)有效——接下来的
        // drawEditorTestWindow() 等调用会改变"上一个 item"是谁。
        ImVec2 itemMin = ImGui::GetItemRectMin();
        const ImVec2 itemMax = ImGui::GetItemRectMax();

        if (mAssetDropHandler.accepts && mAssetDropHandler.drop &&
            ImGui::BeginDragDropTargetCustom(ImRect(itemMin, itemMax), ImGui::GetID("##SceneViewportAssetDrop")))
        {
            // 先偷看 payload 判断类型, 类型不对就不画高亮框也不接收, 见 ImGuiAssetCombo 里同样的做法
            const ImGuiPayload* peek = ImGui::AcceptDragDropPayload(kAssetDragDropType, ImGuiDragDropFlags_AcceptPeekOnly);
            if (peek && mAssetDropHandler.accepts(static_cast<const AssetDragDropPayload*>(peek->Data)->rootClass))
            {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kAssetDragDropType))
                {
                    const AssetDragDropPayload dropped = *static_cast<const AssetDragDropPayload*>(payload->Data);
                    const ImVec2 mouse = ImGui::GetMousePos();
                    const int2 localPixelPos(int32_t(mouse.x - itemMin.x), int32_t(mouse.y - itemMin.y));
                    requestPick(localPixelPos, kDropPickToleranceRadiusPixels,
                        [drop = mAssetDropHandler.drop, guid = dropped.guid, rootClass = dropped.rootClass](PickResult pick)
                        {
                            drop(guid, rootClass, pick);
                        });
                }
            }
            ImGui::EndDragDropTarget();
        }

        ViewportInput input = gatherInput(hovered, itemMin);

        // 右键/中键按下不会让 ImGui 切换焦点窗口, 不主动聚焦的话别的窗口里的文本框会继续接收按键
        if (hovered && (input.mousePressed[1] || input.mousePressed[2]))
            ImGui::SetWindowFocus();

        const bool gameOwnsViewport = playing && hasDefaultCamera;
        const bool anyMouseDown = input.mouseDown[0] || input.mouseDown[1] || input.mouseDown[2];
        const bool gameJustTookViewport = gameOwnsViewport && !mGameOwnedViewport;
        mGameOwnedViewport = gameOwnsViewport;
        if (mGameCursorCaptured)
        {
            if (!gameOwnsViewport || ImGui::GetIO().AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
                releaseGameCursor();
        }
        else if (gameJustTookViewport || (gameOwnsViewport && hovered && (input.mousePressed[0] || input.mousePressed[1] || input.mousePressed[2])))
        {
            SetCursorCaptured(Context::get().getInputSystem().getWindow(), true);
            mGameCursorCaptured = true;
        }
        ImGuiFrontend::setGameInputActive(
            gameOwnsViewport && mGameCursorCaptured,
            gameOwnsViewport && (mGameCursorCaptured || ImGui::IsWindowFocused()),
            gameOwnsViewport
        );

        ImVec2 mouseLocal = ImGui::GetMousePos();
        float2 gizmoPixel(mouseLocal.x - itemMin.x, mouseLocal.y - itemMin.y);
        std::optional<GizmoContext> gizmoContext = makeGizmoContext();
        const ImGuiIO& io = ImGui::GetIO();
        const bool windowFocused = ImGui::IsWindowFocused();
        const bool modalWasActive = mGizmo.isModalActive();
        if (modalWasActive)
            updateGizmoModal(input, gizmoContext, gizmoPixel, windowFocused);

        if (!mGizmoButtonCaptured && !modalWasActive)
        {
            GizmoHandle gizmoHandle = GizmoHandle::None;
            if (gizmoContext && hovered && !input.mouseDown[1] && !input.mouseDown[2])
                gizmoHandle = mGizmo.hitTest(*gizmoContext, gizmoPixel);
            mGizmo.setHighlightedHandle(gizmoHandle);

            if (hovered && input.mousePressed[0] && gizmoHandle != GizmoHandle::None)
            {
                mGizmoButtonCaptured = true;
                if (gizmoContext && mGizmoDragCallbacks.begin && mGizmo.beginDrag(*gizmoContext, gizmoHandle, gizmoPixel))
                {
                    if (mGizmoDragCallbacks.begin(mGizmo.getMode(), mGizmo.getSpace() == GizmoSpace::Globe ? &mGizmo.getGeoCoordSystem() : nullptr))
                        mGizmoDragActive = true;
                    else
                        mGizmo.endDrag();
                }
            }
        }
        else
        {
            if (mGizmoDragActive && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            {
                mGizmoDragCallbacks.cancel();
                mGizmo.endDrag();
                mGizmoDragActive = false;
            }
            else if (mGizmoDragActive && gizmoContext)
            {
                if (std::optional<GizmoDelta> delta = mGizmo.updateDrag(*gizmoContext, gizmoPixel))
                    mGizmoDragCallbacks.update(*delta);
            }

            if (!input.mouseDown[0])
            {
                if (mGizmoDragActive)
                {
                    mGizmoDragCallbacks.end();
                    mGizmo.endDrag();
                    mGizmoDragActive = false;
                }
                mGizmoButtonCaptured = false;
            }
        }

        if (!modalWasActive && !gameOwnsViewport && !anyMouseDown && !mGizmoButtonCaptured && windowFocused &&
            !io.WantTextInput && !io.KeyCtrl && !io.KeyShift && !io.KeyAlt)
        {
            const bool grs = mGizmoKeyScheme == GizmoKeyScheme::GRS;
            std::optional<GizmoMode> requestedMode;
            if (ImGui::IsKeyPressed(grs ? ImGuiKey_G : ImGuiKey_W, false))
                requestedMode = GizmoMode::Translate;
            else if (ImGui::IsKeyPressed(grs ? ImGuiKey_R : ImGuiKey_E, false))
                requestedMode = GizmoMode::Rotate;
            else if (ImGui::IsKeyPressed(grs ? ImGuiKey_S : ImGuiKey_R, false))
                requestedMode = GizmoMode::Scale;

            if (requestedMode && *requestedMode != mGizmo.getMode())
                mGizmo.setMode(*requestedMode);
            else if (requestedMode && hovered && gizmoContext)
                beginGizmoModal(*gizmoContext, gizmoPixel);
        }

        if (mGizmo.isModalActive())
            drawGizmoModalOverlay(gizmoContext, gizmoPixel, itemMin);

        if (mGizmoDragActive || mGizmo.isModalActive() || mGizmo.getHighlightedHandle() != GizmoHandle::None)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        // 点击拾取——不能用"按下/松开两次 ImGui::GetMousePos() 的绝对坐标差"判断有没有拖拽:
        // FlyCameraController 只要按下左键就会立刻 SetCursorCaptured() 切进 GLFW 的
        // GLFW_CURSOR_DISABLED 模式(隐藏 OS 光标、解除屏幕边界限制、只报相对位移), 松开时又会
        // 把光标直接挪回按下时的位置——按住期间读到的绝对坐标是不受约束的合成值, 没有意义。
        // 真正可靠的信号是 mouseDelta 的累计量(disabled 模式下这是唯一还在正常工作的东西,
        // FlyCameraController 自己判断有没有在转向用的也是这个)。点击坐标同理改用按下瞬间的
        // 绝对坐标(这一帧 SetCursorCaptured() 还没被 controller 调用过, 真实有效), 不用松开
        // 瞬间的坐标。
        if (hovered && input.mousePressed[0] && !mGizmoButtonCaptured && !modalWasActive)
        {
            mPickButtonCaptured = true;
            mPickMouseDownPos = ImGui::GetMousePos();
            mPickDragAccum = 0.0f;
        }
        if (mPickButtonCaptured)
        {
            mPickDragAccum += std::abs(input.mouseDeltaX) + std::abs(input.mouseDeltaY);
            if (!input.mouseDown[0])
            {
                mPickButtonCaptured = false;
                if (mPickCallback && mPickDragAccum <= kPickDragThresholdPixels)
                {
                    int2 localPixelPos(
                        int32_t(mPickMouseDownPos.x - itemMin.x),
                        int32_t(mPickMouseDownPos.y - itemMin.y)
                    );
                    const ImGuiIO& pickIo = ImGui::GetIO();
                    requestPick(localPixelPos, kPickToleranceRadiusPixels,
                        [callback = mPickCallback, shift = pickIo.KeyShift, ctrl = pickIo.KeyCtrl](PickResult result)
                        {
                            result.shift = shift;
                            result.ctrl = ctrl;
                            callback(std::move(result));
                        });
                }
            }
        }

        // EditorCamera 没有挂在任何场景上(desiredAttachedScene 为 nullptr)时不参与渲染,
        // 飞行控制器没有意义, 也会跟 gameplay 自己的输入处理抢 WASD/鼠标——直接不 tick。
        if (mController && mAttachedScene)
        {
            ViewportInput controllerInput = input;
            if (mGizmoButtonCaptured)
            {
                controllerInput.mousePressed[0] = false;
                controllerInput.mouseDown[0] = false;
            }
            if (modalWasActive || mGizmo.isModalActive())
            {
                controllerInput.mousePressed[0] = controllerInput.mousePressed[1] = false;
                controllerInput.mouseDown[0] = controllerInput.mouseDown[1] = false;
            }
            mController->tick(mCamera, *mAttachedScene, controllerInput, deltaTime);
        }

        const CameraControllerType previousControllerType = mControllerType;
        if (drawEditorTestWindow(mCamera, mController.get(), scene, mGizmo, mGizmoKeyScheme, mControllerType, mVisualizationSelection)) // TEST WINDOW: 见文件顶部同名函数, 删除时一并去掉
            applyVisualizationMask();
        if (mControllerType != previousControllerType)
            mController = makeController(mControllerType);

        updateGizmoPass();
    }

    void SceneViewport::focusBounds(const Sphered& bounds)
    {
        constexpr double kMinFocusRadius = 0.5;
        const double radius = std::max(bounds.getRadius(), kMinFocusRadius);
        const double aspect = static_cast<double>(mExtent.x) / static_cast<double>(std::max(mExtent.y, 1u));
        const double tanHalfFovX = std::tan(glm::radians(static_cast<double>(mCamera.getFov())) * 0.5);
        const double halfFov = std::atan(std::min(tanHalfFovX, tanHalfFovX / aspect));
        const double distance = radius / std::sin(halfFov);

        if (mController)
            mController->focusOn(mCamera, bounds.getCenter(), distance);
    }

    bool SceneViewport::updateDefaultCameras(Scene* scene, bool playing)
    {
        bool hasDefaultCamera = false;

        TextureProxyHandle targetProxyHandle;
        HString targetName;
        uint2 targetExtent(0, 0);
        if (playing)
        {
            targetProxyHandle = mRenderTarget->getOrCreateTextureProxy();
            targetName = mRenderTarget->getName();
            // 用 mExtent(可见尺寸)而不是 mCapacityExtent(纹理实际分配尺寸)——gameplay
            // Camera 的 OutputRect 默认是整个 [0,0,1,1], 传 mExtent 让它按跟 EditorCamera
            // 同样的方式只画进容量纹理左上角 mExtent 大小的那块, 和 ImGui::Image() 的 UV
            // 子矩形保持一致。
            targetExtent = mExtent;
        }

        for (Entity* const& entity : scene->getEntities())
        {
            for (Camera* camera : entity->getComponents<Camera>())
            {
                // getRenderTarget() 非空说明这个相机本来就有明确的渲染目标(比如小地图),
                // 不属于"默认输出"的范畴, 不需要也不应该改它
                if (camera->getRenderTarget())
                    continue;

                CameraProxyHandle proxyHandle = camera->getProxyHandle();
                if (!proxyHandle.isValid())
                    continue; // 这一帧还没注册完, 下一帧再试

                hasDefaultCamera = true;

                Context::get().getRenderFrontend().enqueueLambda(
                    [proxyHandle, playing, targetProxyHandle, targetName, targetExtent](FrameContext& context)
                    {
                        CameraProxy* cameraProxy = context.getProxyManager().getProxy(proxyHandle);
                        if (!cameraProxy)
                            return;

                        if (playing)
                        {
                            TextureProxy* targetProxy = context.getProxyManager().getProxy(targetProxyHandle);
                            cameraProxy->setRenderTarget(targetProxy, targetName, targetExtent, OutputRouting::Direct_Write);
                        }
                        else
                        {
                            cameraProxy->setRenderTargetExtent(uint2(0, 0));
                        }
                    }
                );
            }
        }

        return hasDefaultCamera;
    }

    ViewportInput SceneViewport::gatherInput(bool hovered, ImVec2 viewportMin) const
    {
        ViewportInput input;
        input.hovered = hovered;

        ImGuiIO& io = ImGui::GetIO();
        input.cursorX = io.MousePos.x - viewportMin.x;
        input.cursorY = io.MousePos.y - viewportMin.y;
        input.viewportWidth = static_cast<float>(mExtent.x);
        input.viewportHeight = static_cast<float>(mExtent.y);
        input.mouseDeltaX = io.MouseDelta.x;
        input.mouseDeltaY = io.MouseDelta.y;
        input.scrollY = io.MouseWheel;
        input.mousePressed[0] = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        input.mousePressed[1] = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        input.mousePressed[2] = ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
        input.mouseDown[0] = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        input.mouseDown[1] = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        input.mouseDown[2] = ImGui::IsMouseDown(ImGuiMouseButton_Middle);

        // WASD/QE 原始按键状态无条件采集, 不按 hovered 过滤——跟 mouseDeltaX/scrollY 一样,
        // 交给下游 FlyCameraController::tick() 按 lookActive(是否按住左键/右键、光标是否
        // 已经被 captureCursor() 捕获)决定要不要用。这里不能用 hovered 把关: 一旦真正进入
        // 捕获状态, GLFW 的 GLFW_CURSOR_DISABLED 模式会让光标位置变成无边界的虚拟坐标,
        // ImGui::IsItemHovered() 在飞行过程中几乎立刻就会判定成 false(鼠标一动就可能报出
        // 视口范围外的坐标), 如果这里还按 hovered 过滤, 正在飞行时移动反而会被意外掐断。
        input.moveForward = ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_UpArrow);
        input.moveBackward = ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_DownArrow);
        input.moveLeft = ImGui::IsKeyDown(ImGuiKey_A) || ImGui::IsKeyDown(ImGuiKey_LeftArrow);
        input.moveRight = ImGui::IsKeyDown(ImGuiKey_D) || ImGui::IsKeyDown(ImGuiKey_RightArrow);
        input.moveUp = ImGui::IsKeyDown(ImGuiKey_E);
        input.moveDown = ImGui::IsKeyDown(ImGuiKey_Q);

        return input;
    }

    void SceneViewport::requestPick(int2 localPixelPos, int32_t radius, std::function<void(PickResult)> callback)
    {
        if (!callback || !mAttachedScene)
            return;

        auto promise = std::make_shared<std::promise<HitTestResult>>();
        std::future<HitTestResult> future = promise->get_future();

        CameraProxyHandle cameraProxyHandle = mCamera.getProxyHandle();
        Context::get().getRenderFrontend().enqueueLambda(
            [cameraProxyHandle, localPixelPos, radius, promise](FrameContext& context)
            {
                if (CameraProxy* cameraProxy = context.getProxyManager().getProxy(cameraProxyHandle))
                    cameraProxy->requestHitTest(HitTestRequest{ localPixelPos, radius, promise });
                else
                    promise->set_value(HitTestResult{});
            }
        );

        // 关联的场景或视口失效后, 不再分发这次拾取结果。
        if (!mPickLifetime)
            mPickLifetime = std::make_shared<int>(0);
        std::weak_ptr<void> pickLifetime = mPickLifetime;
        const ObjectHandle sceneHandle = mAttachedScene->getHandle();
        const double4x4 viewToWorld = glm::inverse(mCamera.getViewMatrix());
        const double4x4 clipToView = glm::inverse(double4x4(mCamera.getProjectionMatrix()));
        const uint2 extent = mExtent;
        Context::get().getRenderFrontend().onFutureReady(
            std::move(future),
            [this, pickLifetime, sceneHandle, callback = std::move(callback), viewToWorld, clipToView, extent, localPixelPos](HitTestResult hit)
            {
                if (pickLifetime.expired())
                    return;
                Scene* requestScene = static_cast<Scene*>(sceneHandle.clazz->resolve(sceneHandle));
                if (!requestScene || mAttachedScene != requestScene)
                    return;
                auto unproject = [&](double2 pixel, double depth)
                {
                    const double4 clip(
                        pixel.x / double(extent.x) * 2.0 - 1.0,
                        1.0 - pixel.y / double(extent.y) * 2.0,
                        depth,
                        1.0
                    );
                    const double4 view = clipToView * clip;
                    return double3(viewToWorld * double4(double3(view) / view.w, 1.0));
                };

                PickResult result;
                result.rayOrigin = double3(viewToWorld[3]);
                const double3 nearPoint = unproject(double2(localPixelPos) + 0.5, 1.0);
                result.rayDirection = float3(glm::normalize(nearPoint - result.rayOrigin));

                if (hit.owner.isValid())
                {
                    if (Component* component = requestScene->findComponent(hit.owner))
                    {
                        result.component = component;
                        result.subIndex = hit.subIndex;
                        result.worldPosition = unproject(double2(hit.pixel) + 0.5, hit.depth);
                    }
                }
                callback(result);
            }
        );
    }
}

namespace hyp
{
    template <> Type* Reflection::createType<ed::CameraControllerType>()
    {
        auto e = new TEnumeration<ed::CameraControllerType>("CameraControllerType");
        e->addValue("Fly", ed::CameraControllerType::Fly);
        e->addValue("Globe", ed::CameraControllerType::Globe);
        e->addValue("Orbit", ed::CameraControllerType::Orbit);
        return e;
    }
}
