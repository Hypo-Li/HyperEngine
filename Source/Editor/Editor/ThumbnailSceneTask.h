#pragma once
#include "ThumbnailGenerator.h"
#include "ThumbnailSceneRenderer.h"
#include <Engine/Mesh/Mesh.h>
#include <Engine/Texture/Texture.h>
#include <Core/Object/GarbageCollector.h>

namespace hyp::ed
{
    bool collectMaterialTextures(Material& material, std::vector<Texture*>& textures);

    class ThumbnailAsset
    {
    public:
        explicit ThumbnailAsset(Asset& asset);
        ~ThumbnailAsset();

    private:
        Guid mGuid;
        bool mUnload;
    };

    class ThumbnailSceneTask final : public IThumbnailGenerator::Task
    {
    public:
        ThumbnailSceneTask(std::function<std::unique_ptr<ThumbnailSceneRenderer>()> prepare,
            std::vector<Texture*> textures, Mesh* mesh, std::shared_ptr<ThumbnailAsset> assetLifetime = {});
        IThumbnailGenerator::Result update() override;

    private:
        struct State
        {
            bool completed = false;
            std::optional<IThumbnailGenerator::Pixels> pixels;
            bool uploadCheckPending = false;
            bool uploadsReady = false;
        };
        // Destroyed last, after the scene and its asset references have been released.
        std::shared_ptr<ThumbnailAsset> mAssetLifetime;
        std::unique_ptr<ThumbnailSceneRenderer> mRenderer;
        std::function<std::unique_ptr<ThumbnailSceneRenderer>()> mPrepare;
        std::vector<Texture*> mTextures;
        Mesh* mMesh = nullptr;
        std::vector<ObjectHandle> mTextureHandles;
        ObjectHandle mMeshHandle;
        std::vector<std::shared_ptr<GCScopeRoot>> mRoots;
        std::shared_ptr<State> mState;
        bool mSubmitted = false;
        uint32_t mWaitFrames = 0;
        uint32_t mRenderedFrames = 0;
    };
}
