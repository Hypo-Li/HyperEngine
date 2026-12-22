#include "PreviewEnvironment.h"
#include "AssetPreviewWindow.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Light/SkyLight.h>
#include <Engine/Context.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Framework/Transform.h>
#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/Environment/SkyLightProxy.h>
#include <Renderer/Proxy/Light/DirectionalLightProxy.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RendererContext.h>

#include <glm/gtc/quaternion.hpp>

#include <future>
#include <memory>
#include <utility>

namespace hyp::ed
{
    PreviewEnvironment::~PreviewEnvironment()
    {
        detach();
    }

    void PreviewEnvironment::attach(Scene& scene)
    {
        detach();
        mAttachedScene = &scene;

        auto& context = Context::get();
        auto& renderFrontend = context.getRenderFrontend();
        SceneProxyHandle sceneProxyHandle = scene.getOrCreateSceneProxy();
        DirectionalLightProxyHandle dirHandle = renderFrontend.allocateProxyHandle<ProxyType::Directional_Light>();
        SkyLightProxyHandle skyHandle = renderFrontend.allocateProxyHandle<ProxyType::Sky_Light>();
        mDirLightProxy = dirHandle;
        mSkyLightProxy = skyHandle;

        if (Asset* asset = context.getAssetManager().getAsset(PreviewAssets::kSkyEnvironmentMap))
            mEnvironmentMap = asset->getOrLoadRootObject<TextureCube>();
        if (mEnvironmentMap)
            mEnvironmentMapRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mEnvironmentMap);
        TextureProxyHandle environmentHandle;
        if (mEnvironmentMap)
            environmentHandle = mEnvironmentMap->getOrCreateTextureProxy();

        mSpecularPrefilter = createObject<TextureCube>(nullptr);
        mSpecularPrefilterRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mSpecularPrefilter);
        mSpecularPrefilter->initialize(128, PixelFormat::RGBA16_SFLOAT);
        TextureProxyHandle prefilterHandle = mSpecularPrefilter->getOrCreateTextureProxy();

        const Quaternion rotation = Transform::eulerAnglesZXYToQuaternion(float3(35.0f, 0.0f, 35.0f));
        const double4x4 worldMatrix{ glm::mat3_cast(glm::dquat(rotation)) };
        const float3 direction = -(rotation * Transform::UpVector);
        auto capturePromise = std::make_shared<std::promise<SkyLightCaptureResult>>();
        renderFrontend.enqueueLambda(
            [sceneProxyHandle, dirHandle, skyHandle, environmentHandle, prefilterHandle,
                worldMatrix, direction, capturePromise = std::move(capturePromise)](FrameContext& frame) mutable
            {
                auto& proxyManager = frame.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                proxyManager.createProxy(dirHandle, *sceneProxy, DirectionalLightProxy::Desc{
                    .light = {
                        .instance = { .visible = true, .worldMatrix = worldMatrix },
                        .intensity = float3(6.0f),
                        .castShadows = true
                    },
                    .direction = direction,
                    .cascadeCount = 4,
                    .cascadeResolution = 2048,
                    .shadowDistance = 400.0f,
                    .distributionExponent = 3.0f,
                    .depthBias = 0.5f,
                    .slopeBias = 0.5f,
                    .cascadeBiasDistribution = 1.0f,
                    .affectAtmosphere = true,
                    .atmosphereSunLightIndex = 0,
                    .transitionFraction = 0.1f,
                    .distanceFadeoutFraction = 0.1f,
                    .shadowFilterQuality = ShadowFilterQuality::PCF_5x5,
                    .shadowCasterMinScreenRadius = 0.0f
                });

                TextureProxy* environment = environmentHandle.isValid() ? proxyManager.getProxy(environmentHandle) : nullptr;
                TextureProxy* prefilter = proxyManager.getProxy(prefilterHandle);
                SkyLightProxy* sky = proxyManager.createProxy(skyHandle, *sceneProxy, SkyLightProxy::Desc{
                    .visible = true,
                    .captureSky = false,
                    .realTimeCapture = false,
                    .environmentMap = environment,
                    .specularPrefilter = prefilter,
                    .capturePosition = double3(0.0),
                    .intensity = 1.0f,
                    .color = float3(1.0f),
                    .packedSHCoeff = std::nullopt
                });
                sky->requestCapture(std::move(capturePromise), prefilter);
            });

        mDirLightVisible = true;
        mSkyLightVisible = true;
        mLastSceneVersion = scene.getChangeVersion() - 1u;
        syncWithScene(scene);
    }

    void PreviewEnvironment::syncWithScene(const Scene& scene)
    {
        if (mAttachedScene != &scene || mLastSceneVersion == scene.getChangeVersion())
            return;
        mLastSceneVersion = scene.getChangeVersion();

        bool hasDirectionalLight = false;
        bool hasSkyLight = false;
        for (Entity* const& entity : scene.getEntities())
        {
            hasDirectionalLight |= entity->getComponent<DirectionalLight>() != nullptr;
            hasSkyLight |= entity->getComponent<SkyLight>() != nullptr;
            if (hasDirectionalLight && hasSkyLight)
                break;
        }

        const bool dirVisible = !hasDirectionalLight;
        const bool skyVisible = !hasSkyLight;
        if (dirVisible != mDirLightVisible)
        {
            mDirLightVisible = dirVisible;
            Context::get().getRenderFrontend().enqueueLambda(
                [handle = DirectionalLightProxyHandle(mDirLightProxy), dirVisible](FrameContext& frame)
                {
                    frame.getProxyManager().getProxy(handle)->setVisible(dirVisible);
                });
        }
        if (skyVisible != mSkyLightVisible)
        {
            mSkyLightVisible = skyVisible;
            Context::get().getRenderFrontend().enqueueLambda(
                [handle = SkyLightProxyHandle(mSkyLightProxy), skyVisible](FrameContext& frame)
                {
                    frame.getProxyManager().getProxy(handle)->setVisible(skyVisible);
                });
        }
    }

    void PreviewEnvironment::detach()
    {
        if (!mAttachedScene)
            return;

        auto& renderFrontend = Context::get().getRenderFrontend();
        if (mDirLightProxy.isValid())
        {
            DirectionalLightProxyHandle handle(mDirLightProxy);
            renderFrontend.enqueueLambda([handle](FrameContext& frame)
            {
                auto& proxyManager = frame.getProxyManager();
                proxyManager.getProxy(handle)->clearCachedViewIds(Context::get().getRendererContext().getViewDataManager());
                proxyManager.destroyProxy(handle);
            });
            renderFrontend.freeProxyHandle(handle);
            mDirLightProxy.reset();
        }
        if (mSkyLightProxy.isValid())
        {
            SkyLightProxyHandle handle(mSkyLightProxy);
            renderFrontend.enqueueLambda([handle](FrameContext& frame)
            {
                frame.getProxyManager().destroyProxy(handle);
            });
            renderFrontend.freeProxyHandle(handle);
            mSkyLightProxy.reset();
        }
        mSpecularPrefilterRoot.reset();
        mEnvironmentMapRoot.reset();
        mSpecularPrefilter = nullptr;
        mEnvironmentMap = nullptr;
        mAttachedScene = nullptr;
        mLastSceneVersion = 0;
        mDirLightVisible = false;
        mSkyLightVisible = false;
    }
}
