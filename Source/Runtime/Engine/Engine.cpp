#include <algorithm>
#include <chrono>
#include <utility>

#include "Engine.h"
#include "Context.h"
#include "Texture/Texture.h"
#include "Mesh/StaticMesh.h"
#include "Mesh/SkeletalMesh.h"
#include <Core/Common/LogSystem.h>
#include <Core/Common/Timer.h>
#include <Core/Plugin/PluginManager.h>
#include <Platform/Platform.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/RenderFrontend.h>

namespace hyp
{
    Engine::Engine(Context::Environment environment)
    {
        auto& gc = GarbageCollector::get();
        gc.registerPreRetirementCallback(Scene::staticClass(), [](Object* object)
        {
            auto* scene = static_cast<Scene*>(object);
            if (scene->getPlayState() == PlayState::Stopped)
                return false;
            scene->setPlayState(PlayState::Stopped);
            return true;
        });
        // 尽量早启动日志——后面任何一步(Config 解析、Window/RenderSystem 初始化)失败都想
        // 有日志能记下来。logDir 用可执行文件所在目录而不是当前工作目录, 跟 Config 里各个
        // 资源目录路径解析同一个原则(不依赖进程启动时的工作目录设置)。
        LogSystem::get().init(Platform::getExecutableDir() / "Logs");
#ifndef NDEBUG
        LogSystem::get().setLogLevel(LogLevel::Debug);
#endif

        PluginManager::get().scanDirectory(Platform::getExecutableDir() / "Plugins");
        PluginManager::get().loadStartupPlugins();

        mConfig = std::make_unique<Config>();

        auto& context = Context::get();
        context.setEnvironment(environment);
        context.setConfig(mConfig.get());

        mWindow = std::make_unique<Window>(
            static_cast<int>(mConfig->getWindowWidth()),
            static_cast<int>(mConfig->getWindowHeight()),
            mConfig->getWindowTitle()
        );

        mInputSystem = std::make_unique<InputSystem>(*mWindow);
        mRenderSystem = std::make_unique<RenderSystem>(*mWindow, mConfig->getRHIBackend(), mConfig->getShaderDir(), mConfig->getResourceDir());
        mAssetManager = std::make_unique<AssetManager>();
        mAssetManager->initialize(mConfig->getEngineAssetDir(), mConfig->getProjectAssetDir());

        mPhysicsSystem = std::make_unique<PhysicsSystem>();
        mPhysicsSystem->initialize();
        mPhysicsSystem->setLayerSettings(mConfig->getPhysicsLayerSettings());

        mWorkerThreadPool = std::make_unique<WorkerThreadPool>();

        mVideoSystem = std::make_unique<VideoSystem>();
        mVideoSystem->initialize();

        context.setInputSystem(mInputSystem.get());
        context.setRenderFrontend(&mRenderSystem->getFrontend());
        context.setRendererContext(&mRenderSystem->getRendererContext());
        context.setAssetManager(mAssetManager.get());
        context.setRenderTagRegistry(&mRenderSystem->getBackend().getRenderTagRegistry());
        context.setPhysicsSystem(mPhysicsSystem.get());
        context.setVideoSystem(mVideoSystem.get());
    }

    Engine::~Engine()
    {
        shutdown();

        auto& context = Context::get();
        mAssetManager.reset();
        context.setAssetManager(nullptr);
        context.setVideoSystem(nullptr);
        mVideoSystem.reset();
        mPhysicsSystem.reset();
        context.setPhysicsSystem(nullptr);
        mRenderSystem.reset();
        context.setRenderTagRegistry(nullptr);
        context.setRenderFrontend(nullptr);
        context.setRendererContext(nullptr);
        context.setInputSystem(nullptr);
        context.setConfig(nullptr);

        // 插件里创建的对象的虚表在动态库里, 必须等上面所有子系统销毁之后才能卸载
        PluginManager::get().shutdown();

        // 尽量晚才停日志——保证上面这些清理过程里如果有任何 LOG_* 调用也能被记录下来。
        LogSystem::get().shutdown();
    }

    void Engine::run()
    {
        auto beginTime = std::chrono::high_resolution_clock::now();
        auto prevTime = beginTime;
        while (!mWindow->shouldClose())
        {
            auto currTime = std::chrono::high_resolution_clock::now();
            float deltaTime = std::chrono::duration<float>(currTime - prevTime).count();
            prevTime = currTime;
            tick(deltaTime);
        }
    }

    void Engine::shutdown()
    {
        if (mShutdown)
            return;
        mShutdown = true;
        mVideoSystem->shutdown();
        if (mWorkerThreadPool)
            mWorkerThreadPool->shutdown();
        mRenderSystem->getFrontend().drainCallbacks();
        onPreTick = {};
        onPreRender = {};
        setScene(nullptr);
        if (mAssetManager)
            mAssetManager->shutdown();
        mRenderSystem->getFrontend().drainCallbacks();
        // 预销毁或析构期间可能注册新类型，不能跨回调保存类型表的迭代器。
        const auto& classes = Reflection::getClasses();
        for (size_t i = 0; i < classes.size(); ++i)
            if (const Object* object = classes[i]->getDefaultObject())
                const_cast<Object*>(object)->invokePreDestroy();
        const bool collected = GarbageCollector::get().collectGarbage(true, false);
        mRenderSystem->getFrontend().drainCallbacks();
        mPhysicsSystem->shutdown();
        mRenderSystem->shutdown();
        if (collected)
            for (size_t i = 0; i < classes.size(); ++i)
                classes[i]->destroyDefaultObject();
    }

    std::vector<LogicThreadFrameTiming> Engine::takeLogicTimings()
    {
        return std::exchange(mLogicTimings, {});
    }

    void Engine::tick(float deltaTime)
    {
        auto& gc = GarbageCollector::get();
        gc.tick(deltaTime);
        const bool timingCapture = std::exchange(mTimingRequested, false);
        const uint32_t tickIndex = mTickIndex++;
        auto& renderFrontend = mRenderSystem->getFrontend();
        if (timingCapture)
            renderFrontend.clearBlockedSpans();

        renderFrontend.beginFrame(timingCapture);

        Timer tickTimer;
        if (timingCapture)
            tickTimer.start();

        LogicThreadFrameTiming timing;
        struct ScopedPhaseTimer
        {
            float& outMs;
            const RenderFrontend& frontend;
            bool enabled;
            double blockedBefore = 0.0;
            Timer timer;

            ScopedPhaseTimer(float& out, const RenderFrontend& fe, bool capture)
                : outMs(out), frontend(fe), enabled(capture)
            {
                if (enabled)
                {
                    blockedBefore = frontend.blockedTotalSeconds();
                    timer.start();
                }
            }

            ScopedPhaseTimer(const ScopedPhaseTimer&) = delete;
            ScopedPhaseTimer& operator=(const ScopedPhaseTimer&) = delete;

            ~ScopedPhaseTimer()
            {
                if (!enabled)
                    return;
                timer.stop();
                const double blockedSeconds = frontend.blockedTotalSeconds() - blockedBefore;
                outMs = static_cast<float>(std::max(timer.totalSeconds() - blockedSeconds, 0.0) * 1e3);
            }
        };

        auto phaseScope = [&](float& outMs)
        {
            return ScopedPhaseTimer(outMs, renderFrontend, timingCapture);
        };

        {
            auto scope = phaseScope(timing.inputMs);
            mInputSystem->tick(deltaTime);
        }

        mAssetManager->pollAsync();

        {
            auto scope = phaseScope(timing.preTickMs);
            if (onPreTick)
                onPreTick(deltaTime);
        }

        {
            auto scope = phaseScope(timing.sceneMs);
            if (mScene)
                mScene->tick(deltaTime);
        }

        mVideoSystem->tick(deltaTime);

        {
            auto scope = phaseScope(timing.preRenderMs);
            if (onPreRender)
                onPreRender();
        }

        {
            auto scope = phaseScope(timing.renderSubmitMs);
            renderFrontend.render(deltaTime);
            renderFrontend.endFrame();
        }

        if (timingCapture)
        {
            tickTimer.stop();

            timing.tickIndex = tickIndex;
            timing.beginSeconds = tickTimer.startSeconds();
            timing.intervalMs = deltaTime * 1000.0f;
            timing.tickMs = static_cast<float>(tickTimer.totalSeconds() * 1000.0);
            timing.blockedSpans = renderFrontend.takeBlockedSpans();
            for (const TimeSpan& span : timing.blockedSpans)
                timing.blockedMs += span.durationMs;
            if (mLogicTimings.size() >= 512)
                mLogicTimings.erase(mLogicTimings.begin());
            mLogicTimings.push_back(timing);
        }
    }

}
