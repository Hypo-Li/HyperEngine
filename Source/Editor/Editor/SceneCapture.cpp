#include "SceneCapture.h"

#include <Engine/Context.h>
#include <Engine/Framework/Scene.h>
#include <RenderBase/DeferredTaskQueue.h>
#include <RenderBase/FrameContext.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/RenderFrontend.h>
#include <Renderer/RendererContext.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>
#include <RHI/Device.h>
#include <stb_image_write.h>

#include <chrono>
#include <cstring>

namespace hyp::ed
{
    namespace
    {
        struct ReadbackPromise
        {
            std::promise<std::optional<std::vector<uint8_t>>> value;
            bool completed = false;
            ~ReadbackPromise() { if (!completed) value.set_value(std::nullopt); }
            void complete(std::optional<std::vector<uint8_t>> pixels)
            {
                completed = true;
                value.set_value(std::move(pixels));
            }
        };

        struct ReadbackData
        {
            rg::TextureHandle source;
            rg::BufferHandle destination;
            TRefCountPtr<rhi::Buffer> buffer;
            std::shared_ptr<ReadbackPromise> promise;
        };
    }

    SceneCapture::SceneCapture(Scene& scene, double3 position, float3 forward, float3 up, uint2 extent,
        float fov, float nearPlane, float farPlane, float exposureCompensation,
        Completion complete, std::function<bool()> cancelled) :
        mTarget(createObject<RenderTarget>(nullptr)),
        mTargetRoot(GarbageCollector::get(), mTarget), mSceneRoot(GarbageCollector::get(), &scene), mExtent(extent),
        mComplete(std::move(complete)), mCancelled(std::move(cancelled))
    {
        mTarget->setName("SceneCapture"_hs);
        mTarget->setFormat(PixelFormat::RGBA8_UNORM);
        mTarget->setReadbackEnabled(true);
        mTarget->setSize(extent.x, extent.y);
        mCamera.setRenderTarget(mTarget, extent);
        mCamera.setViewportExtent(extent);
        mCamera.setPosition(position);
        mCamera.setOrientation(forward, up);
        mCamera.setPerspective(fov, nearPlane, farPlane);
        auto settings = mCamera.getPostProcessSettings();
        settings.exposure.enabled = true;
        settings.exposure.mode = ExposureMode::Manual;
        // Unit base exposure: compensation is measured relative to the unexposed scene.
        settings.exposure.aperture = 1.0f;
        settings.exposure.shutterSpeed = 1.0f;
        settings.exposure.iso = 100.0f;
        settings.exposure.exposureCompensation = exposureCompensation;
        mCamera.setPostProcessSettings(settings);
        mCamera.attachToScene(&scene);
    }

    SceneCapture::~SceneCapture() = default;

    void SceneCapture::cancel(const char* reason)
    {
        if (mComplete && !mCancelled())
            mComplete({}, reason);
        mComplete = {};
    }

    bool SceneCapture::update()
    {
        if (mCancelled())
            return true;
        if (!mReadback.valid() || mReadback.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return false;
        auto pixels = mReadback.get();
        if (!pixels)
        {
            cancel("Scene image readback failed.");
            return true;
        }
        std::vector<uint8_t> png;
        auto write = [](void* context, void* data, int size)
        {
            auto& output = *static_cast<std::vector<uint8_t>*>(context);
            const auto* bytes = static_cast<const uint8_t*>(data);
            output.insert(output.end(), bytes, bytes + size);
        };
        if (!stbi_write_png_to_func(write, &png, static_cast<int>(mExtent.x), static_cast<int>(mExtent.y),
            4, pixels->data(), static_cast<int>(mExtent.x * 4)))
            cancel("Failed to encode scene image as PNG.");
        else
        {
            mComplete(std::move(png), nullptr);
            mComplete = {};
        }
        return true;
    }

    void SceneCapture::render()
    {
        // Allow the independent view's temporal effects to accumulate before readback.
        if (mReadback.valid() || ++mFrameCount < 32)
            return;
        auto promise = std::make_shared<ReadbackPromise>();
        mReadback = promise->value.get_future();
        const HString targetName = mTarget->getName();
        const uint2 extent = mExtent;
        const uint32_t rowPitch = (extent.x * 4 + 255u) & ~255u;
        Context::get().getRenderFrontend().enqueueLambda([targetName, extent, rowPitch, promise](FrameContext& frame)
        {
            if (!frame.getRenderGraph().getBlackboard().get<rg::TextureHandle>(targetName).isValid())
            {
                promise->complete(std::nullopt);
                return;
            }
            auto& backend = Context::get().getRendererContext().getRenderBackend();
            rhi::BufferDesc desc;
            desc.size = size_t(rowPitch) * extent.y;
            desc.usage = rhi::BufferUsage::Transfer_Dst;
            TRefCountPtr<rhi::Buffer> buffer = backend.getDevice().createBuffer(desc, rhi::MemoryType::Gpu_To_Cpu);
            frame.getRenderGraph().addTransferPass<ReadbackData>("SceneCaptureReadback"_hs,
                [targetName, buffer, promise](rg::RenderGraph::Builder& builder, ReadbackData& data)
                {
                    data.source = builder.transfer(builder.getBlackboard().get<rg::TextureHandle>(targetName), rg::AccessType::Read_Only);
                    data.destination = builder.accessBuffer(builder.importBuffer("SceneCaptureReadbackBuffer"_hs, buffer.get()),
                        rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                    data.buffer = buffer;
                    data.promise = promise;
                    builder.markSideEffect();
                },
                [&backend, extent, rowPitch](rg::ExecuteContext& context, ReadbackData& data)
                {
                    rhi::BufferTextureCopyRegion region;
                    region.bufferOffset = 0;
                    region.bytesPerRow = rowPitch;
                    region.rowsPerTexture = extent.y;
                    region.slice = { rhi::TextureAspect::Color, 0, 0, 1 };
                    region.textureOffset = { 0, 0, 0 };
                    region.textureExtent = { extent.x, extent.y, 1 };
                    context.getCommandList().copyTextureToBuffer(&context.getTexture(data.source)->getTexture(),
                        context.getBuffer(data.destination), { &region, 1 });
                    backend.getDeferredTaskQueue().push([buffer = std::move(data.buffer), promise = std::move(data.promise), extent, rowPitch]() mutable
                    {
                        std::optional<std::vector<uint8_t>> pixels;
                        if (const void* mapped = buffer->map())
                        {
                            pixels.emplace(size_t(extent.x) * extent.y * 4);
                            const auto* source = static_cast<const uint8_t*>(mapped);
                            for (uint32_t row = 0; row < extent.y; ++row)
                                std::memcpy(pixels->data() + size_t(row) * extent.x * 4,
                                    source + size_t(row) * rowPitch, size_t(extent.x) * 4);
                            buffer->unmap();
                        }
                        promise->complete(std::move(pixels));
                    }, kMaxFramesInFlight);
                });
        });
    }
}
