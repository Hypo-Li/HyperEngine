#pragma once
#include <Engine/Engine.h>
#include "EditorMenuBar.h"
#include "EditorTabBar.h"
#include "EditorTabManager.h"
#include "ShortcutTable.h"
#include "SceneSelection.h"
#include "UndoStack.h"
#include "ThumbnailProvider.h"
#include "Visualizer/SceneVisualization.h"

#include <LanguageIntelligence/Providers/SlangProvider.h>
#include <CSharpBinding/CSharpBindingBackend.h>

#include <memory>
#include <cstdint>

struct ImDrawData;

namespace hyp
{
    class Asset;
}

#if HYP_WITH_PYTHON
namespace hyp::py
{
    class PythonHost;
}
#endif

namespace hyp::ed
{
#if HYP_WITH_PYTHON
    class McpServer;
    class SceneCapture;
#endif
    class ModuleServiceRegistration
    {
    public:
        ModuleServiceRegistration();
    };

    class Editor
    {
    public:
        Editor();

        ~Editor();

        void run();

        // 销毁编辑场景并从快照反序列化出新的 Scene 接管, 之前持有的编辑场景内对象指针随之失效
        void play();

        void pause();

        void resume();

        void stop();

        // 强制跑一次 onTick(), 跑完自动回到 Paused
        void stepFrame();

        PlayState getPlayState() const;

        bool saveCurrentScene();

        void requestScene(Asset& asset);

        void saveAll();

#if HYP_WITH_PYTHON
        py::PythonHost& getPythonHost() noexcept { return *mPythonHost; }

        McpServer& getMcpServer() noexcept { return *mMcpServer; }
#endif

    private:
        struct SceneSnapshot;

        static SceneSnapshot captureSceneSnapshot(Scene* scene);
        static Scene* restoreSceneFromSnapshot(const SceneSnapshot& snapshot);

        // 没有可用的默认场景时会新建并保存一个空场景资产
        static Asset& resolveDefaultSceneAsset(Engine& engine);

        void bindGlobalShortcuts();

#if HYP_WITH_PYTHON
        std::unique_ptr<McpServer> createMcpServer();
#endif

        bool compileScriptsForPlay();

        void drawSceneSwitchPopup();
        void switchScene(Asset& asset);

    private:
        ModuleServiceRegistration mModuleServiceRegistration;
        std::unique_ptr<lang::DiagnosticsService> mSlangdKeepAlive;

        Engine mEngine;
#if HYP_WITH_PYTHON
        std::unique_ptr<py::PythonHost> mPythonHost;
        std::unique_ptr<McpServer> mMcpServer;
        std::unique_ptr<SceneCapture> mSceneCapture;
        bool mPythonSceneModified = false;
#endif
        ThumbnailProvider mThumbnailProvider;
        SceneSelection mSelection;
        UndoStack mUndoStack;
        // Play 期间暂存编辑模式的撤销历史, Edit 模式下为空
        UndoStack mPlaySavedUndoStack;
        std::unique_ptr<cs::CSharpBindingBackend> mScriptBackend;
        uint64_t mScriptPlayGeneration = 0;
        Scene* mCurrentScene = nullptr;
        std::unique_ptr<SceneVisualization> mSceneVisualization;

        // 根对象始终就是 mCurrentScene
        Asset* mCurrentSceneAsset;
        Guid mPendingSceneGuid{};
        bool mSceneSwitchConfirmOpen = false;

        std::unique_ptr<SceneSnapshot> mEditSceneSnapshot;

        EditorTabManager mTabManager;
        ShortcutTable mGlobalShortcuts;
        EditorMenuBar mMenuBar;
        EditorTabBar mTabBar;

        // onPreTick 里画完 ImGui 存下的快照, onPreRender 里录进 EditorPresent pass
        ImDrawData* mPendingDrawData = nullptr;
    };
}
