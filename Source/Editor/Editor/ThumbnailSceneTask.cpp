#include "ThumbnailSceneTask.h"
#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Context.h>
#include <Engine/Material/MaterialInstance.h>
#include <Engine/Material/MaterialTemplate.h>
#include <RenderBase/FrameContext.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/Proxy/GeometryProxy.h>
#include <RenderBase/Proxy/ProxyManager.h>
#include <RenderBase/Proxy/TextureProxy.h>
#include <RenderBase/RenderFrontend.h>
#include <RenderBase/RenderGraph/RenderGraph.h>

#include <algorithm>
#include <type_traits>

namespace hyp::ed
{
    namespace
    {
        constexpr uint32_t kThumbnailRenderFrameCount = 32;
    }

    ThumbnailAsset::ThumbnailAsset(Asset& asset) :
        mGuid(asset.getRootGuid()),
        mUnload(asset.getState() == AssetState::Unloaded)
    {
    }

    ThumbnailAsset::~ThumbnailAsset()
    {
        if (!mUnload)
            return;
        Asset* asset = Context::get().getAssetManager().getAsset(mGuid);
        if (asset && !asset->isDirty())
            asset->tryUnload();
    }

    bool collectMaterialTextures(Material& material, std::vector<Texture*>& textures)
    {
        auto* materialTemplate = dynamic_cast<MaterialTemplate*>(&material);
        auto* instance = dynamic_cast<MaterialInstance*>(&material);
        if (instance)
            materialTemplate = instance->getTemplate();
        if (!materialTemplate)
            return false;

        bool valid = true;
        auto collect = [&](MaterialParameterValue value)
        {
            value.visit([&](auto& sampled)
            {
                using Value = std::decay_t<decltype(sampled)>;
                Texture* texture = nullptr;
                if constexpr (is_sampled_texture_v<Value>)
                    texture = sampled.texture;
                else if constexpr (std::is_same_v<Value, SampledFont>)
                    texture = sampled.font ? sampled.font->getPages() : nullptr;
                else
                    return;
                if (!texture)
                {
                    valid = false;
                    return;
                }
                if (std::none_of(textures.begin(), textures.end(), [texture](Texture* existing)
                    { return existing == texture; }))
                    textures.emplace_back(texture);
            });
        };
        for (uint32_t i = 0; i < materialTemplate->getParameterCount(); ++i)
        {
            auto value = instance ? instance->getParameterEffectiveValue(i) : materialTemplate->getParameterDefaultValue(i);
            if (!value)
                return false;
            collect(std::move(*value));
        }
        for (const auto& parameter : materialTemplate->getPrivateTextures())
            collect(parameter.value);
        return valid;
    }

    ThumbnailSceneTask::ThumbnailSceneTask(std::function<std::unique_ptr<ThumbnailSceneRenderer>()> prepare,
        std::vector<Texture*> textures, Mesh* mesh, std::shared_ptr<ThumbnailAsset> assetLifetime) :
        mAssetLifetime(std::move(assetLifetime)), mPrepare(std::move(prepare)), mTextures(std::move(textures)), mMesh(mesh),
        mState(std::make_shared<State>())
    {
        for (Texture* texture : mTextures)
        {
            mRoots.push_back(std::make_shared<GCScopeRoot>(GarbageCollector::get(), texture));
            mTextureHandles.push_back(texture->getHandle());
        }
        if (mMesh)
        {
            mRoots.push_back(std::make_shared<GCScopeRoot>(GarbageCollector::get(), mMesh));
            mMeshHandle = mMesh->getHandle();
        }
    }

    IThumbnailGenerator::Result ThumbnailSceneTask::update()
    {
        using Status = IThumbnailGenerator::Status;
        for (const ObjectHandle& handle : mTextureHandles)
            if (!handle.clazz || !handle.clazz->resolve(handle))
                return { Status::Retry, {} };
        if (mMesh && (!mMeshHandle.clazz || !mMeshHandle.clazz->resolve(mMeshHandle)))
            return { Status::Retry, {} };
        if (mState->completed)
        {
            if (!mState->pixels)
                return { Status::Retry, {} };
            return { Status::Success, std::move(*mState->pixels) };
        }
        if (mSubmitted)
            return {};
        if (!mState->uploadsReady)
        {
            if (++mWaitFrames >= 600)
                return { Status::Retry, {} };
            if (mState->uploadCheckPending)
                return {};

            std::vector<TextureProxyHandle> textureHandles;
            textureHandles.reserve(mTextures.size());
            for (Texture* texture : mTextures)
                textureHandles.push_back(texture->getOrCreateTextureProxy());
            std::vector<GeometryProxyHandle> geometryHandles;
            if (mMesh)
            {
                if (mMesh->getLODCount() == 0)
                    return { Status::Retry, {} };
                for (uint32_t i = 0; i < mMesh->getLODCount(); ++i)
                {
                    auto handle = mMesh->getOrCreateGeometryProxy(i);
                    if (!handle.isValid())
                        return { Status::Retry, {} };
                    geometryHandles.push_back(handle);
                }
            }

            auto promise = std::make_shared<std::promise<bool>>();
            auto future = promise->get_future();
            std::weak_ptr<State> state = mState;
            mState->uploadCheckPending = true;
            auto& frontend = Context::get().getRenderFrontend();
            // Retain resources until the render-thread check has finished, even after cancellation.
            frontend.onFutureReady(std::move(future), [state, roots = mRoots](bool ready)
            {
                if (auto out = state.lock())
                {
                    out->uploadCheckPending = false;
                    out->uploadsReady = ready;
                }
            });
            frontend.enqueueLambda([textureHandles = std::move(textureHandles),
                geometryHandles = std::move(geometryHandles), promise](FrameContext& frame)
            {
                struct UploadData {};
                frame.getRenderGraph().addTransferPass<UploadData>("ThumbnailResourceUpload"_hs,
                    [](rg::RenderGraph::Builder& builder, UploadData&) { builder.markSideEffect(); },
                    [textureHandles, geometryHandles, promise](rg::ExecuteContext& context, UploadData&)
                    {
                        bool ready = true;
                        auto& manager = context.getRenderBackend().getProxyManager();
                        for (auto handle : textureHandles)
                        {
                            auto* texture = manager.getProxy(handle);
                            if (!texture)
                                ready = false;
                            else
                            {
                                ready = texture->prepare(context.getCommandList()) && ready;
                            }
                        }
                        for (auto handle : geometryHandles)
                        {
                            auto* geometry = manager.getProxy(handle);
                            if (!geometry || !geometry->prepare(context.getCommandList()))
                                ready = false;
                        }
                        promise->set_value(ready);
                    });
            });
            return {};
        }
        if (!mRenderer)
        {
            mRenderer = mPrepare();
            mPrepare = {};
            if (!mRenderer)
                return { Status::Retry, {} };
        }
        mRenderer->update();
        if (++mRenderedFrames < kThumbnailRenderFrameCount)
            return {};

        mSubmitted = true;
        auto future = mRenderer->render();
        std::weak_ptr<State> state = mState;
        Context::get().getRenderFrontend().onFutureReady(std::move(future),
            [state](std::optional<IThumbnailGenerator::Pixels> pixels)
            {
                if (auto out = state.lock())
                {
                    out->pixels = std::move(pixels);
                    out->completed = true;
                }
            });
        return {};
    }
}
