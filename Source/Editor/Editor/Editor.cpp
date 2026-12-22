#include "Editor.h"
#include "SceneCapture.h"
#include "MainEditor/SceneView.h"
#include "MainEditor/MainEditorTab.h"
#include "AssetEditorTab.h"

#include <HypImGui/ImGuiFrontend.h>
#include <HypImGui/ImGuiBackend.h>
#include <HypImGui/ImGuiAssetCombo.h>
#include <Engine/Context.h>
#include <RenderBase/Proxy/ProxyManager.h>
#include <RenderBase/RenderFrontend.h>
#include <RenderBase/Proxy/TextureProxy.h>
#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/RendererContext.h>

#include <Core/Math/Math.h>
#include <Core/Serialization/Serializer.h>
#include <Core/Serialization/SerializeContext.h>
#include <Core/Serialization/BinarySaver.h>
#include <Core/Serialization/BinaryLoader.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Common/LogSystem.h>
#include <Core/Common/ModuleServiceRegistry.h>
#include <FontUtility/FontUtility.h>
#include <MeshUtility/MeshUtility.h>
#include <ShaderCompiler/SlangShaderCompiler.h>
#include <TextureUtility/TextureUtility.h>
#include <Platform/Platform.h>
#include "ScriptBuildService.h"
#if HYP_WITH_PYTHON
#include <PythonBinding/Host/PythonHost.h>
#include "EntityBounds.h"
#include <McpServer/McpServer.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iterator>
#endif

#include <imgui.h>

#include <array>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string_view>

namespace hyp::ed
{
    ModuleServiceRegistration::ModuleServiceRegistration()
    {
        ModuleServiceRegistry::get().registerService<IShaderCompiler>(std::make_unique<SlangShaderCompiler>());
        ModuleServiceRegistry::get().registerService<ITextureUtility>(std::make_unique<TextureUtility>());
        ModuleServiceRegistry::get().registerService<IMeshUtility>(std::make_unique<MeshUtility>());
        ModuleServiceRegistry::get().registerService<IFontUtility>(std::make_unique<FontUtility>());
    }

    struct EditorPresentData
    {
        ImDrawData* drawData;
        std::vector<TextureProxyHandle> prepareTextures;
    };

    Editor::Editor() :
        mSlangdKeepAlive(std::make_unique<lang::DiagnosticsService>()),
        mEngine(Context::Environment::Editor),
#if HYP_WITH_PYTHON
        mPythonHost(std::make_unique<py::PythonHost>(py::Context{
            [this] { return mEngine.getScene(); },
            [this]
            {
                Scene* scene = mEngine.getScene();
                mSelection.syncScene(scene);
                std::vector<Entity*> entities;
                if (scene)
                {
                    for (Guid guid : mSelection.getSelectedEntityIds())
                    {
                        if (Entity* entity = scene->findEntity(guid))
                            entities.push_back(entity);
                    }
                }
                return entities;
            },
            [this]
            {
                mSelection.syncScene(mEngine.getScene());
                return mSelection.getLastSelectedEntity();
            },
            [](Entity& entity, bool includeChildren)
            {
                return computeEntityBounds(entity, includeChildren);
            }
        })),
        mMcpServer(createMcpServer()),
#endif
        mCurrentSceneAsset(&resolveDefaultSceneAsset(mEngine)),
        mTabManager(*this, mEngine, mSelection, mUndoStack, mThumbnailProvider),
        mGlobalShortcuts(ShortcutTable::Route::Global),
        mMenuBar(mTabManager, mGlobalShortcuts),
        mTabBar(mTabManager)
    {
        bindGlobalShortcuts();

        mCurrentScene = mCurrentSceneAsset->getOrLoadRootObject<Scene>();
        mEngine.setScene(mCurrentScene);
        mTabManager.getMainTab().setScene(mCurrentScene);

        auto& window = mEngine.get<Window>();
        auto& renderSystem = mEngine.get<RenderSystem>();
        auto& inputSystem = mEngine.get<InputSystem>();
        auto& renderBackend = renderSystem.getBackend();

        ImGuiFrontend::init(window, renderBackend, inputSystem, mEngine.get<Config>().getResourceDir());
        rhi::TextureFormat surfaceFormat = renderBackend.getDevice().getSwapchain()->getSurfaceTextureFormat();
        ImGuiBackend::initRenderer(renderBackend, surfaceFormat);

        // 放在 onPreTick 让视口拖拽引起的相机改动赶在 Scene::tick() 的 gather 之前生效
        mEngine.setPreTickCallback(
            [this](float)
            {
                mSelection.syncScene(mEngine.getScene());
#if HYP_WITH_PYTHON
                mMcpServer->update();
                if (mSceneCapture && mSceneCapture->update())
                    mSceneCapture.reset();
#endif
                if (getPlayState() == PlayState::Stopped)
                    mCurrentSceneAsset->setDirty(mUndoStack.isModified()
#if HYP_WITH_PYTHON
                        || mPythonSceneModified
#endif
                    );
                ImGuiFrontend::beginFrame();
                mThumbnailProvider.update();

                mGlobalShortcuts.update();

                if (ImGui::BeginMainMenuBar())
                {
                    mMenuBar.drawMenus();
                    // 菜单栏内的 Separator() 画的是竖线
                    ImGui::Separator();
                    mTabBar.draw();
                    ImGui::EndMainMenuBar();
                }
                mTabManager.draw(ImGui::GetFrameHeight());
                drawSceneSwitchPopup();

                // 拖拽预览统一在这里画: 拖拽源所在的 tab 不是当前激活的就不会被画, 内置预览会退化成 "..."
                if (const ImGuiPayload* payload = ImGui::GetDragDropPayload())
                {
                    if (payload->IsDataType(kAssetDragDropType))
                    {
                        const AssetDragDropPayload& dropped = *static_cast<const AssetDragDropPayload*>(payload->Data);
                        if (dropped.icon)
                        {
                            float iconSize = ImGui::GetFrameHeight() * 2.0f;
                            float cursorScale = ImGui::GetStyle().MouseCursorScale;
                            ImVec2 mousePos = ImGui::GetIO().MousePos;
                            // BeginTooltip() 在拖拽源/目标之外调用时不会贴着鼠标, 这里复刻 ImGui 贴鼠标的偏移公式
                            ImVec2 tooltipPos(mousePos.x + 16.0f * cursorScale, mousePos.y + 10.0f * cursorScale);
                            ImGui::SetNextWindowPos(tooltipPos);
                            ImGui::BeginTooltip();
                            ImGui::Image(dropped.icon, ImVec2(iconSize, iconSize));
                            ImGui::EndTooltip();
                        }
                    }
                }

                if (Scene* scene = mEngine.getScene())
                {
                    if (!mSceneVisualization)
                        mSceneVisualization = std::make_unique<SceneVisualization>(*scene);
                    mSceneVisualization->setSelection(mSelection.getSelectedEntityIds());
                    mSceneVisualization->update();
                }

                mPendingDrawData = ImGuiFrontend::endFrameAndSnapshot();
            }
        );

        // EditorPresent 必须在每个 view 的 PresentPass 之后加入渲染图, 所以放在 onPreRender
        mEngine.setPreRenderCallback(
            [this]()
            {
#if HYP_WITH_PYTHON
                if (mSceneCapture)
                {
                    const uint2 size = mEngine.get<Window>().getFramebufferSize();
                    if (size.x == 0 || size.y == 0)
                    {
                        mSceneCapture->cancel("Scene capture requires a renderable editor window.");
                        mSceneCapture.reset();
                    }
                    else
                        mSceneCapture->render();
                }
#endif
                // 在主线程采集快照随命令传下去: 渲染线程现场遍历 mTabManager 可能读到创建 proxy 的命令还没排到的新窗口
                std::vector<TextureProxyHandle> prepareTextures;
                mThumbnailProvider.collectPrepareTextures(prepareTextures);
                mTabManager.collectPrepareTextures(prepareTextures);

                ImDrawData* drawData = mPendingDrawData;
                Context::get().getRenderFrontend().enqueueLambda(
                    [drawData, prepareTextures = std::move(prepareTextures)](FrameContext& context) mutable
                    {
                        context.getRenderGraph().addPresentPass<EditorPresentData>(
                            "EditorPresent"_hs,
                            [drawData, &prepareTextures](rg::RenderGraph::Builder& builder, EditorPresentData& data)
                            {
                                data.drawData = drawData;
                                data.prepareTextures = std::move(prepareTextures);
                            },
                            [](rg::ExecuteContext& context, EditorPresentData& data)
                            {
                                // 这些纹理只给 ImGui 用, 没有别的路径会替它们调 prepare()
                                auto& cmdList = context.getCommandList();
                                auto& proxyManager = context.getRenderBackend().getProxyManager();
                                for (TextureProxyHandle handle : data.prepareTextures)
                                {
                                    if (TextureProxy* proxy = proxyManager.getProxy(handle))
                                        proxy->prepare(cmdList);
                                }

                                // prepare() 会插 barrier, 必须在 beginPass() 之前
                                context.beginPass();
                                ImGuiBackend::renderDrawData(cmdList, data.drawData);
                            },
                            rg::PassFlags::Skip_Begin_Pass
                        );
                    }
                );
            }
        );
    }

    void Editor::bindGlobalShortcuts()
    {
        mGlobalShortcuts.bind("Undo", ImGuiMod_Ctrl | ImGuiKey_Z,
            [this]
            {
                if (UndoStack* stack = mTabManager.getFocusedUndoStack())
                    stack->undo();
            });
        mGlobalShortcuts.bind("Redo", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z,
            [this]
            {
                if (UndoStack* stack = mTabManager.getFocusedUndoStack())
                    stack->redo();
            });
        mGlobalShortcuts.bind(kShortcutSaveCurrentAsset, ImGuiMod_Ctrl | ImGuiKey_S,
            [this]
            {
                if (EditorTab* tab = mTabManager.getActiveTab())
                    tab->save();
            });
        mGlobalShortcuts.bind(kShortcutSaveAll, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, [this] { saveAll(); });
        mGlobalShortcuts.bind("PreviousTab",ImGuiMod_Ctrl | ImGuiKey_Q, [this] { mTabManager.activatePreviousTab(); });
        mGlobalShortcuts.bind("NextTab", ImGuiMod_Ctrl | ImGuiKey_E, [this] { mTabManager.activateNextTab(); });
    }

#if HYP_WITH_PYTHON
    std::unique_ptr<McpServer> Editor::createMcpServer()
    {
        using Json = nlohmann::json;
        auto result = [](const Json& value, bool error = false) {
            return Json{{"content", Json::array({{{"type", "text"}, {"text", value.dump()}}})}, {"isError", error}};
        };
        McpServer::Handlers handlers;
        handlers.emplace("editor_status", McpServer::Handler{[this, result](const Json&) {
            Scene* scene = mEngine.getScene();
            return result({{"scene_available", scene != nullptr}, {"play_state", scene && scene->getPlayState() != PlayState::Stopped ? "playing_or_paused" : "stopped"},
                {"python_available", true}, {"undo_available", false}});
        }, {}, {}});
        handlers.emplace("python_api", McpServer::Handler{[result](const Json& arguments) {
            std::ifstream input(Platform::getExecutableDir() / "PythonAPI.md", std::ios::binary);
            if (!input)
                return result({{"error", "Python API documentation was not found."}}, true);
            std::string documentation(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
            documentation.erase(std::remove(documentation.begin(), documentation.end(), '\r'), documentation.end());
            if (arguments.contains("topic"))
            {
                const std::string heading = "## " + arguments.at("topic").get<std::string>() + "\n";
                const size_t begin = documentation.find(heading);
                if (begin == std::string::npos)
                    return result({{"error", "Unknown documentation topic; call without a topic to see the full reference."}}, true);
                const size_t end = documentation.find("\n## ", begin + heading.size());
                documentation = documentation.substr(begin, end == std::string::npos ? end : end - begin);
            }
            return result({{"documentation", documentation}});
        }, {}, {"topic"}});
        handlers.emplace("reset_python", McpServer::Handler{[this, result](const Json&) {
            mPythonHost->reset();
            return result({{"reset", true}});
        }, {}, {}});
        handlers.emplace("get_asset_thumbnail", McpServer::Handler{{}, {"path"}, {},
            [this, result](const Json& arguments, std::function<void(const Json&)> complete, std::function<bool()> cancelled) {
                const std::string path = arguments.at("path").get<std::string>();
                Asset* asset = mEngine.get<AssetManager>().getAsset(path);
                if (!asset)
                {
                    LOG_WARN("Cannot get thumbnail: asset '{}' was not found.", path);
                    complete(result({{"error", "Asset not found."}, {"path", path}}, true));
                    return;
                }
                const std::string type = asset->getRootClass() ? std::string(asset->getRootClass()->getName().toStringView()) : "unknown";
                mThumbnailProvider.requestThumbnailPng(asset->getRootGuid(),
                    [path, type, complete = std::move(complete), result](std::vector<uint8_t> png, std::string error) {
                        if (!error.empty())
                        {
                            LOG_WARN("Cannot get thumbnail for '{}': {}", path, error);
                            complete(result({{"error", error}, {"path", path}}, true));
                            return;
                        }
                        complete(McpServer::imageResult(png, "image/png", Json{{"path", path}, {"class_name", type}}.dump()));
                    }, std::move(cancelled));
            }});
        handlers.emplace("capture_scene", McpServer::Handler{{}, {"position", "target"},
            {"up", "horizontal_fov", "width", "height", "near_plane", "far_plane", "exposure_compensation"},
            [this, result](const Json& arguments, std::function<void(const Json&)> complete, std::function<bool()> cancelled)
            {
                auto fail = [&](const char* message) {
                    LOG_WARN("Cannot capture scene: {}", message);
                    complete(result({{"error", message}}, true));
                };
                Scene* scene = mEngine.getScene();
                if (!scene) { fail("No scene is active."); return; }
                if (mSceneCapture) { fail("Another scene capture is already in progress."); return; }
                auto readVector = [](const Json& value) {
                    return double3(value[0].get<double>(), value[1].get<double>(), value[2].get<double>());
                };
                const double3 position = readVector(arguments.at("position"));
                const double3 target = readVector(arguments.at("target"));
                const double3 up = arguments.contains("up") ? readVector(arguments.at("up")) : double3(0.0, 0.0, 1.0);
                const double3 direction = target - position;
                const double directionLength = glm::length(direction);
                const double upLength = glm::length(up);
                const double fov = arguments.value("horizontal_fov", 90.0);
                const double nearPlane = arguments.value("near_plane", 0.01);
                const double farPlane = arguments.value("far_plane", 0.0);
                const double compensation = arguments.value("exposure_compensation", 0.0);
                const int64_t width = arguments.value("width", int64_t(1024));
                const int64_t height = arguments.value("height", int64_t(576));
                auto finite = [](double3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
                if (!finite(position) || !finite(target) || !finite(up) || !std::isfinite(directionLength) ||
                    !std::isfinite(upLength) || directionLength < 1e-6 || upLength < 1e-6 ||
                    glm::length(glm::cross(direction / directionLength, up / upLength)) < 1e-4 ||
                    !std::isfinite(fov) || fov <= 1.0 || fov >= 179.0 ||
                    !std::isfinite(nearPlane) || nearPlane < 1e-6 || nearPlane > 1e6 ||
                    !std::isfinite(farPlane) || (farPlane != 0.0 && (farPlane <= nearPlane || farPlane > 1e9)) ||
                    !std::isfinite(compensation) || compensation < -20.0 || compensation > 20.0 ||
                    width < 16 || width > 2048 || height < 16 || height > 2048)
                {
                    fail("Invalid camera parameters, exposure or image dimensions.");
                    return;
                }
                const float3 forward = float3(direction / directionLength);
                const float3 cameraUp = float3(up / upLength);
                const Json metadata = {{"position", arguments.at("position")}, {"target", arguments.at("target")},
                    {"up", Json::array({cameraUp.x, cameraUp.y, cameraUp.z})}, {"horizontal_fov", fov},
                    {"width", width}, {"height", height}, {"near_plane", nearPlane}, {"far_plane", farPlane},
                    {"exposure", {{"mode", "manual"}, {"aperture", 1.0}, {"shutter_speed", 1.0},
                        {"iso", 100.0}, {"compensation", compensation}}}};
                mSceneCapture = std::make_unique<SceneCapture>(*scene, position, forward, cameraUp,
                    uint2(static_cast<uint32_t>(width), static_cast<uint32_t>(height)),
                    static_cast<float>(fov), static_cast<float>(nearPlane), static_cast<float>(farPlane),
                    static_cast<float>(compensation),
                    [complete = std::move(complete), result, metadata](std::vector<uint8_t> png, const char* error)
                    {
                        if (error)
                        {
                            LOG_WARN("Cannot capture scene: {}", error);
                            complete(result({{"error", error}}, true));
                        }
                        else complete(McpServer::imageResult(png, "image/png", metadata.dump()));
                    }, std::move(cancelled));
            }});
        handlers.emplace("execute_python", McpServer::Handler{[this, result](const Json& arguments) {
            Scene* scene = mEngine.getScene();
            if (!scene || scene->getPlayState() != PlayState::Stopped)
                return result({{"executed", false}, {"error", "Python scripts require a stopped scene."}}, true);
            const auto execution = mPythonHost->execute(arguments.at("source").get<std::string>());
            if (execution.executed)
                mPythonSceneModified = true;
            return result({{"executed", execution.executed}, {"succeeded", execution.succeeded}, {"stdout", execution.standardOutput},
                {"stderr", execution.standardError}, {"error", execution.error}, {"undo_available", false},
                {"message", "Script changes may persist even after an error and cannot be undone."}}, !execution.succeeded);
        }, {"source"}, {}});
        return std::make_unique<McpServer>(
            mEngine.get<Config>().getResourceDir() / "McpServer" / "tools.json",
            std::move(handlers));
    }
#endif

    Editor::~Editor()
    {
#if HYP_WITH_PYTHON
        mMcpServer->stop();
        mSceneCapture.reset();
#endif
        mTabManager.clear();
#if HYP_WITH_PYTHON
        mMcpServer.reset();
        mPythonHost.reset();
#endif
        mSceneVisualization.reset();
        mCurrentScene->invokePreDestroy();
        mCurrentScene = nullptr;
        mCurrentSceneAsset->forceUnload();
        mThumbnailProvider.shutdown();
        mEngine.shutdown();
        ImGuiBackend::shutdown();
        ImGuiFrontend::shutdown();
    }

    void Editor::run()
    {
        mEngine.run();
    }

    struct Editor::SceneSnapshot
    {
        Guid rootGuid;
        std::vector<uint8_t> bodyData;
        std::vector<uint8_t> bulkSection;
        std::vector<AssetImportEntry> importEntries;
        std::vector<AssetExportEntry> exportEntries;
    };

    Editor::SceneSnapshot Editor::captureSceneSnapshot(Scene* scene)
    {
        SceneSnapshot snapshot;
        snapshot.rootGuid = scene->getGuid();

        SerializeContext saveContext(false, snapshot.rootGuid);
        BinarySaver saver;
        Serializer saveSerializer(saver, saveContext);
        Object* rootObject = scene;
        saveSerializer.serializeObject(rootObject);

        snapshot.bodyData = saver.pack();
        snapshot.bulkSection = saveContext.getBulkSection();
        snapshot.importEntries = saveContext.getImportEntries();
        snapshot.exportEntries = saveContext.getExportEntries();
        return snapshot;
    }

    Scene* Editor::restoreSceneFromSnapshot(const SceneSnapshot& snapshot)
    {
        SerializeContext loadContext(true, snapshot.rootGuid);
        loadContext.setImportEntries(snapshot.importEntries);
        loadContext.setExportEntries(snapshot.exportEntries);
        loadContext.setBulkSection(snapshot.bulkSection);

        auto& assetManager = Context::get().getAssetManager();
        for (const AssetImportEntry& importEntry : snapshot.importEntries)
        {
            Asset* asset = assetManager.getAsset(importEntry.guid);
            loadContext.registerKnownObject(importEntry.guid, asset ? asset->getOrLoadRootObject() : nullptr);
        }

        BinaryLoader loader;
        loader.unpack(snapshot.bodyData);
        Serializer loadSerializer(loader, loadContext);
        Object* loadedRoot = nullptr;
        loadSerializer.serializeObject(loadedRoot);

        return static_cast<Scene*>(loadedRoot);
    }

    Asset& Editor::resolveDefaultSceneAsset(Engine& engine)
    {
        Config& config = engine.get<Config>();
        AssetManager& assetManager = engine.get<AssetManager>();

        const std::string& defaultScenePath = config.getDefaultScenePath();
        if (!defaultScenePath.empty())
        {
            Asset* asset = assetManager.getAsset(defaultScenePath);
            if (asset && asset->getRootClass() == Scene::staticClass())
                return *asset;
        }

        constexpr const char* kDefaultScenePath = "Project/DefaultScene";

        Asset* existingAsset = assetManager.getAsset(kDefaultScenePath);
        if (existingAsset && existingAsset->getRootClass() == Scene::staticClass())
        {
            config.setDefaultScenePath(existingAsset->getPath());
            return *existingAsset;
        }

        Scene* emptyScene = createObject<Scene>(nullptr);
        Asset* asset = assetManager.createAsset(kDefaultScenePath, emptyScene);
        assert(asset && "Project/DefaultScene is already taken by a different asset");
        asset->save();
        config.setDefaultScenePath(asset->getPath());
        return *asset;
    }

    void Editor::play()
    {
        assert(mCurrentScene->getPlayState() == PlayState::Stopped);

        if (!compileScriptsForPlay())
            return;

#if HYP_WITH_PYTHON
        if (mSceneCapture) { mSceneCapture->cancel("Scene changed during capture."); mSceneCapture.reset(); }
#endif

        mEditSceneSnapshot = std::make_unique<SceneSnapshot>(captureSceneSnapshot(mCurrentScene));
        mTabManager.getMainTab().setScene(nullptr);

        // mEngine 和 mCurrentSceneAsset 也持有当前场景的引用, 必须一起放手才会真正销毁, 否则新旧两棵树的 guid 会同时注册进 GuidRegistry
        mSceneVisualization.reset();
        mCurrentScene->invokePreDestroy();
        mCurrentScene = nullptr;
        mEngine.setScene(nullptr);
        mCurrentSceneAsset->forceUnload();

        mCurrentScene = restoreSceneFromSnapshot(*mEditSceneSnapshot);
        mCurrentSceneAsset->setRootObject(mCurrentScene);
        mEngine.setScene(mCurrentScene);
        mTabManager.getMainTab().setScene(mCurrentScene);
        mCurrentScene->getScriptSystem().setBackend(mScriptBackend.get());
        mCurrentScene->setPlayState(PlayState::Playing);
        mSelection.clear();

        mPlaySavedUndoStack = std::move(mUndoStack);
        mUndoStack = UndoStack();
    }

    void Editor::pause()
    {
        assert(mCurrentScene->getPlayState() != PlayState::Stopped);
        mCurrentScene->setPlayState(PlayState::Paused);
    }

    void Editor::resume()
    {
        assert(mCurrentScene->getPlayState() != PlayState::Stopped);
        mCurrentScene->setPlayState(PlayState::Playing);
    }

    void Editor::stop()
    {
#if HYP_WITH_PYTHON
        if (mSceneCapture) { mSceneCapture->cancel("Scene changed during capture."); mSceneCapture.reset(); }
#endif
        assert(mCurrentScene->getPlayState() != PlayState::Stopped);
        assert(mEditSceneSnapshot);
        mCurrentScene->setPlayState(PlayState::Stopped);
        mTabManager.getMainTab().setScene(nullptr);

        mSceneVisualization.reset();
        mCurrentScene->invokePreDestroy();
        mCurrentScene = nullptr;
        mEngine.setScene(nullptr);
        mCurrentSceneAsset->forceUnload();

        mCurrentScene = restoreSceneFromSnapshot(*mEditSceneSnapshot);
        mCurrentSceneAsset->setRootObject(mCurrentScene);
        mEditSceneSnapshot = nullptr;
        mEngine.setScene(mCurrentScene);
        mTabManager.getMainTab().setScene(mCurrentScene);
        mSelection.clear();

        mUndoStack = std::move(mPlaySavedUndoStack);
    }

    void Editor::stepFrame()
    {
        assert(mCurrentScene->getPlayState() == PlayState::Paused);
        mCurrentScene->requestStep();
    }

    PlayState Editor::getPlayState() const
    {
        Scene* scene = mEngine.getScene();
        return scene ? scene->getPlayState() : PlayState::Stopped;
    }

    bool Editor::saveCurrentScene()
    {
        assert(getPlayState() == PlayState::Stopped);

        bool saved = mCurrentSceneAsset->save();
        if (!saved)
        {
            LOG_ERROR("Failed to save scene '{}'.", mCurrentSceneAsset->getPath());
            return false;
        }
        mUndoStack.markSaved();
#if HYP_WITH_PYTHON
        mPythonSceneModified = false;
#endif
        return true;
    }

    void Editor::requestScene(Asset& asset)
    {
        if (&asset == mCurrentSceneAsset || asset.getRootClass() != Scene::staticClass())
            return;
        if (getPlayState() != PlayState::Stopped)
        {
            LOG_WARN("Cannot switch scenes while playing.");
            return;
        }
        if (!mPendingSceneGuid.isValid())
            mPendingSceneGuid = asset.getRootGuid();
    }

    void Editor::drawSceneSwitchPopup()
    {
        if (!mPendingSceneGuid.isValid())
            return;

        Asset* asset = mEngine.get<AssetManager>().getAsset(mPendingSceneGuid);
        if (!asset || getPlayState() != PlayState::Stopped)
        {
            mPendingSceneGuid = {};
            mSceneSwitchConfirmOpen = false;
            return;
        }

        bool modified = mUndoStack.isModified();
#if HYP_WITH_PYTHON
        modified = modified || mPythonSceneModified;
#endif
        if (!mSceneSwitchConfirmOpen && !modified)
        {
            mPendingSceneGuid = {};
            switchScene(*asset);
            return;
        }

        if (!mSceneSwitchConfirmOpen)
        {
            ImGui::OpenPopup("Unsaved Scene###ConfirmSceneSwitch");
            mSceneSwitchConfirmOpen = true;
        }
        if (!ImGui::BeginPopupModal("Unsaved Scene###ConfirmSceneSwitch", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;

        ImGui::Text("Save changes to '%s' before switching scenes?", mCurrentSceneAsset->getPath().c_str());
        if (ImGui::Button("Save"))
        {
            if (saveCurrentScene())
            {
                mPendingSceneGuid = {};
                mSceneSwitchConfirmOpen = false;
                ImGui::CloseCurrentPopup();
                switchScene(*asset);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard"))
        {
            mPendingSceneGuid = {};
            mSceneSwitchConfirmOpen = false;
            ImGui::CloseCurrentPopup();
            switchScene(*asset);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            mPendingSceneGuid = {};
            mSceneSwitchConfirmOpen = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void Editor::switchScene(Asset& asset)
    {
        Scene* scene = asset.getOrLoadRootObject<Scene>();
        if (!scene)
        {
            LOG_ERROR("Failed to load scene '{}'.", asset.getPath());
            return;
        }

#if HYP_WITH_PYTHON
        if (mSceneCapture) { mSceneCapture->cancel("Scene changed during capture."); mSceneCapture.reset(); }
#endif
        mTabManager.getMainTab().setScene(nullptr);
        mSelection.syncScene(nullptr);
        mUndoStack.clear();
        mSceneVisualization.reset();
        mCurrentScene->invokePreDestroy();
        mCurrentScene = nullptr;
        mEngine.setScene(nullptr);
        mCurrentSceneAsset->forceUnload();
        mCurrentSceneAsset->setDirty(false);

        mCurrentSceneAsset = &asset;
        mCurrentScene = scene;
        mEngine.setScene(mCurrentScene);
        mTabManager.getMainTab().setScene(mCurrentScene);
        mSelection.syncScene(mCurrentScene);
        mUndoStack.markSaved();
#if HYP_WITH_PYTHON
        mPythonSceneModified = false;
#endif
    }

    void Editor::saveAll()
    {
        for (const std::unique_ptr<AssetEditorTab>& tab : mTabManager.getAssetTabs())
        {
            if (tab->hasUnsavedChanges() && !tab->applyPendingChanges())
            {
                tab->onApplyBlocked(EditorTab::PendingApplyAction::Save, [this] { saveAll(); });
                tab->requestFocus();
                return;
            }
        }

        std::vector<Asset*> dirtyAssets;
        Context::get().getAssetManager().forEachAsset(
            [&](Asset* asset)
            {
                if (asset->isDirty() && asset != mCurrentSceneAsset)
                    dirtyAssets.push_back(asset);
            });
        for (Asset* asset : dirtyAssets)
        {
            if (!asset->save())
                LOG_ERROR("Failed to save asset '{}'.", asset->getPath());
        }

        if (getPlayState() == PlayState::Stopped)
            saveCurrentScene();
    }

    bool Editor::compileScriptsForPlay()
    {
        for (const std::unique_ptr<AssetEditorTab>& tab : mTabManager.getAssetTabs())
        {
            if (tab->hasUnsavedChanges() && !tab->applyPendingChanges())
            {
                tab->requestFocus();
                return false;
            }
        }

        ScriptBuildService& buildService = ScriptBuildService::get();
        const ScriptBuildResult build = buildService.build(mEngine.get<AssetManager>());
        switch (build.status)
        {
        case ScriptBuildResult::Status::No_Scripts:
            mScriptBackend.reset();
            return true;
        case ScriptBuildResult::Status::Unavailable:
            return false;
        case ScriptBuildResult::Status::Failed:
            LOG_ERROR("C# Play compilation failed: {}", build.compiler.error);
            return false;
        case ScriptBuildResult::Status::Succeeded:
            break;
        }

        const ScriptCompilerResult& result = build.compiler;
        if (result.outputs.size() != 1)
        {
            LOG_ERROR("C# Play currently requires exactly one script assembly, but {} were produced.", result.outputs.size());
            return false;
        }

        const ScriptCompilerOutput& compiledAssembly = result.outputs.front();
        const std::filesystem::path runtimeAssemblyPath = buildService.getOutputDirectory() /
            (std::string(compiledAssembly.assemblyName.toStringView()) + ".Play." +
                std::to_string(++mScriptPlayGeneration) + ".dll");
        std::error_code copyError;
        std::filesystem::copy_file(compiledAssembly.assemblyPath, runtimeAssemblyPath,
            std::filesystem::copy_options::overwrite_existing, copyError);
        if (copyError)
        {
            LOG_ERROR("Failed to stage C# runtime assembly: {}", copyError.message());
            return false;
        }

        const ManagedArtifacts& runtimeArtifacts = buildService.getRuntimeArtifacts();
        DotNetError error;
        mScriptBackend = std::make_unique<cs::CSharpBindingBackend>();
        if (!mScriptBackend->initialize(runtimeArtifacts.runtimeConfig, runtimeArtifacts.assembly,
                runtimeAssemblyPath, &error))
        {
            LOG_ERROR("Failed to initialize CSharpBinding: {}", error.message);
            mScriptBackend.reset();
            return false;
        }
        return true;
    }
}
