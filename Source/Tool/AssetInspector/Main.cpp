#include "AssetInspectorApp.h"

#include <Core/Common/LogSystem.h>
#include <Core/Common/Timer.h>
#include <Engine/Config.h>
#include <Engine/Input/InputSystem.h>
#include <HypImGui/ImGuiBackend.h>
#include <HypImGui/ImGuiFrontend.h>
#include <Platform/Platform.h>
#include <Platform/Window.h>
#include <RenderBase/FrameContext.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/RenderFrontend.h>
#include <RenderBase/RenderGraph/RenderGraph.h>

#include <filesystem>
#include <string>
#include <string_view>

using namespace hyp;

namespace
{
    struct InspectorPresentData
    {
        ImDrawData* drawData = nullptr;
    };
}

int main(int argc, char* argv[])
{
    LogSystem::get().init(Platform::getExecutableDir() / "Logs");
#ifndef NDEBUG
    LogSystem::get().setLogLevel(LogLevel::Debug);
#endif

    Config config;

    std::filesystem::path engineAssetRoot = config.getEngineAssetDir();
    std::filesystem::path projectAssetRoot = config.getProjectAssetDir();
    std::filesystem::path initialFile;
    bool dumpJsonHeadless = false;

    for (int i = 1; i < argc; ++i)
    {
        std::string_view arg(argv[i]);
        if (arg == "--engine-assets" && i + 1 < argc)
        {
            engineAssetRoot = argv[++i];
        }
        else if (arg == "--project-assets" && i + 1 < argc)
        {
            projectAssetRoot = argv[++i];
        }
        else if (arg == "--dump-json")
        {
            dumpJsonHeadless = true;
        }
        else if (!arg.starts_with("--") && initialFile.empty())
        {
            initialFile = arg;
        }
    }

    if (dumpJsonHeadless && !initialFile.empty())
    {
        inspector::AssetIndex index;
        if (!engineAssetRoot.empty())
            index.scanDirectory(engineAssetRoot, inspector::AssetSourceKind::Engine);
        if (!projectAssetRoot.empty())
            index.scanDirectory(projectAssetRoot, inspector::AssetSourceKind::Project);
        index.validateImports();

        inspector::ParsedAsset parsed = inspector::AssetParser::parseFile(
            initialFile, initialFile.filename().string(), inspector::AssetSourceKind::Standalone, index
        );
        std::printf("%s\n", inspector::AssetParser::exportToJson(parsed).dump(2).c_str());
        return parsed.headerOk ? 0 : 1;
    }

    Window window(1600, 960, "HyperEngine AssetInspector");
    InputSystem inputSystem(window);
    RenderBackend renderBackend(window, config.getRHIBackend(), config.getShaderDir(), config.getResourceDir());
    RenderFrontend renderFrontend(renderBackend);

    ImGuiFrontend::init(window, renderBackend, inputSystem, config.getResourceDir());
    ImGuiBackend::initRenderer(renderBackend, renderBackend.getDevice().getSwapchain()->getSurfaceTextureFormat());

    inspector::AssetInspectorApp app;
    app.initialize(engineAssetRoot, projectAssetRoot, initialFile);

    Timer frameTimer;
    frameTimer.start();
    double prevSeconds = frameTimer.totalSeconds();

    while (!window.shouldClose() && !app.shouldExit())
    {
        Window::pollEvents();

        const double nowSeconds = frameTimer.totalSeconds();
        const float deltaTime = static_cast<float>(nowSeconds - prevSeconds);
        prevSeconds = nowSeconds;

        inputSystem.tick(deltaTime);

        renderFrontend.beginFrame(false);
        ImGuiFrontend::beginFrame();
        app.drawUi();
        ImDrawData* drawData = ImGuiFrontend::endFrameAndSnapshot();

        renderFrontend.enqueueLambda([drawData](FrameContext& context)
        {
            context.getRenderGraph().addPresentPass<InspectorPresentData>(
                "AssetInspectorPresent"_hs,
                [drawData](rg::RenderGraph::Builder&, InspectorPresentData& data)
                {
                    data.drawData = drawData;
                },
                [](rg::ExecuteContext& execContext, InspectorPresentData& data)
                {
                    ImGuiBackend::renderDrawData(execContext.getCommandList(), data.drawData);
                }
            );
        });

        renderFrontend.render(deltaTime);
        renderFrontend.endFrame();
    }

    renderFrontend.drainCallbacks();
    renderFrontend.shutdown();
    renderBackend.shutdown();
    renderBackend.drainPendingWork();

    ImGuiBackend::shutdown();
    ImGuiFrontend::shutdown();
    return 0;
}
