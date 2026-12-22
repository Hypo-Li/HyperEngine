#include "ThumbnailSceneRenderer.h"
#include "ThumbnailGenerator.h"

#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Light/SkyLight.h>
#include <Engine/Context.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Texture/TextureCube.h>
#include <RenderBase/DeferredTaskQueue.h>
#include <RenderBase/FrameContext.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/RenderFrontend.h>
#include <Renderer/RendererContext.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>
#include <RHI/Device.h>

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace hyp::ed
{
    namespace
    {
        constexpr uint32_t kReadbackRowPitch = (kThumbnailSize * 4 + 255u) & ~255u;

        struct ThumbnailReadbackPromise
        {
            std::promise<std::optional<std::vector<uint8_t>>> value;
            bool completed = false;

            ~ThumbnailReadbackPromise()
            {
                if (!completed)
                    value.set_value(std::nullopt);
            }

            void complete(std::optional<std::vector<uint8_t>> pixels)
            {
                completed = true;
                value.set_value(std::move(pixels));
            }
        };

        struct ThumbnailReadbackData
        {
            rg::TextureHandle source;
            rg::BufferHandle destination;
            TRefCountPtr<rhi::Buffer> buffer;
            std::shared_ptr<ThumbnailReadbackPromise> promise;
        };
    }

    ThumbnailSceneRenderer::ThumbnailSceneRenderer(TextureCube& environmentMap) :
        mScene(createObject<Scene>(nullptr)),
        mSceneRoot(GarbageCollector::get(), mScene),
        mRenderTarget(createObject<RenderTarget>(nullptr)),
        mRenderTargetRoot(GarbageCollector::get(), mRenderTarget)
    {
        Entity* light = mScene->createEntity("Light");
        light->getTransform().setWorldRotationEuler(float3(35.0f, 0.0f, 35.0f));
        light->addComponent<DirectionalLight>();
        SkyLight* skyLight = mScene->createEntity("SkyLight")->addComponent<SkyLight>();
        skyLight->setEnvironmentMap(&environmentMap);
        skyLight->setLightSource(SkyLightSource::Environment_Map);
        skyLight->setRealTimeCapture(false);

        mRenderTarget->setName("Thumbnail.Scene"_hs);
        mRenderTarget->setFormat(PixelFormat::RGBA8_UNORM);
        mRenderTarget->setReadbackEnabled(true);
        mRenderTarget->setSize(kThumbnailSize, kThumbnailSize);
        mCamera.setRenderTarget(mRenderTarget, { kThumbnailSize, kThumbnailSize });
        mCamera.setViewportExtent({ kThumbnailSize, kThumbnailSize });
        PostProcessSettings postProcess = mCamera.getPostProcessSettings();
        postProcess.antiAliasing.method = AntiAliasingMethod::TAA;
        postProcess.exposure.enabled = false;
        mCamera.setPostProcessSettings(postProcess);
        mCamera.attachToScene(mScene);
    }

    ThumbnailSceneRenderer::~ThumbnailSceneRenderer()
    {
        mCamera.attachToScene(nullptr);
        if (mScene)
            mScene->invokePreDestroy();
    }

    void ThumbnailSceneRenderer::frameBounds(const Spheref& bounds)
    {
        float3 center = bounds.getCenter();
        float radius = bounds.getRadius();
        if (!std::isfinite(radius) || !std::isfinite(center.x) ||
            !std::isfinite(center.y) || !std::isfinite(center.z) ||
            radius < 0.0f)
        {
            center = float3(0.0f);
            radius = 1.0f;
        }
        else if (radius == 0.0f)
        {
            radius = 0.01f;
        }
        const float nearPlane = std::max(radius * 0.001f, 0.000001f);
        mCamera.setPerspective(30.0f, nearPlane, 0.0f);
        const float halfFov = glm::radians(mCamera.getFov()) * 0.5f;
        // UE's thumbnail orbit rotates around the target before applying its view-axis conversion.
        const float orbitPitch = glm::radians(-11.25f);
        const float orbitYaw = glm::radians(-22.5f);
        const float3 forward(
            std::cos(orbitPitch) * std::sin(orbitYaw),
            std::cos(orbitPitch) * std::cos(orbitYaw),
            std::sin(orbitPitch));
        const float3 worldUp(0.0f, 0.0f, 1.0f);
        const float distance = std::max(radius * 1.05f / std::sin(halfFov), radius + nearPlane * 2.0f);
        mCamera.setPosition(double3(center) - double3(forward) * double(distance));
        mCamera.setOrientation(forward, worldUp);
    }

    void ThumbnailSceneRenderer::update()
    {
        mScene->tick(0.0f);
    }

    std::future<std::optional<std::vector<uint8_t>>> ThumbnailSceneRenderer::render()
    {
        auto promise = std::make_shared<ThumbnailReadbackPromise>();
        auto future = promise->value.get_future();
        HString targetName = mRenderTarget->getName();
        Context::get().getRenderFrontend().enqueueLambda(
            [targetName, promise](FrameContext& frame)
            {
                auto& backend = Context::get().getRendererContext().getRenderBackend();
                rhi::BufferDesc desc;
                desc.size = size_t(kReadbackRowPitch) * kThumbnailSize;
                desc.usage = rhi::BufferUsage::Transfer_Dst;
                TRefCountPtr<rhi::Buffer> buffer = backend.getDevice().createBuffer(desc, rhi::MemoryType::Gpu_To_Cpu);
                frame.getRenderGraph().addTransferPass<ThumbnailReadbackData>(
                    "ThumbnailReadback"_hs,
                    [targetName, buffer, promise](rg::RenderGraph::Builder& builder, ThumbnailReadbackData& data)
                    {
                        data.source = builder.transfer(builder.getBlackboard().get<rg::TextureHandle>(targetName), rg::AccessType::Read_Only);
                        data.destination = builder.accessBuffer(builder.importBuffer("ThumbnailReadbackBuffer"_hs, buffer.get()),
                            rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                        data.buffer = buffer;
                        data.promise = promise;
                    },
                    [&backend](rg::ExecuteContext& context, ThumbnailReadbackData& data)
                    {
                        rhi::BufferTextureCopyRegion region;
                        region.bufferOffset = 0;
                        region.bytesPerRow = kReadbackRowPitch;
                        region.rowsPerTexture = kThumbnailSize;
                        region.slice = { rhi::TextureAspect::Color, 0, 0, 1 };
                        region.textureOffset = { 0, 0, 0 };
                        region.textureExtent = { kThumbnailSize, kThumbnailSize, 1 };
                        context.getCommandList().copyTextureToBuffer(&context.getTexture(data.source)->getTexture(),
                            context.getBuffer(data.destination), { &region, 1 });
                        backend.getDeferredTaskQueue().push(
                            [buffer = std::move(data.buffer), promise = std::move(data.promise)]() mutable
                            {
                                std::optional<std::vector<uint8_t>> pixels;
                                if (const void* mapped = buffer->map())
                                {
                                    pixels.emplace(size_t(kThumbnailSize) * kThumbnailSize * 4);
                                    const auto* source = static_cast<const uint8_t*>(mapped);
                                    for (uint32_t row = 0; row < kThumbnailSize; ++row)
                                        std::memcpy(pixels->data() + size_t(row) * kThumbnailSize * 4,
                                            source + size_t(row) * kReadbackRowPitch, size_t(kThumbnailSize) * 4);
                                    buffer->unmap();
                                }
                                promise->complete(std::move(pixels));
                            }, kMaxFramesInFlight);
                    });
            });
        return future;
    }
}
