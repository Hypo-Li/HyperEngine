#pragma once

#include "Viewport/EditorCamera.h"

#include <Core/Math/Sphere.h>
#include <Core/Object/GarbageCollector.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Texture/RenderTarget.h>

#include <future>
#include <optional>
#include <vector>

namespace hyp
{
    class TextureCube;
}

namespace hyp::ed
{
    class ThumbnailSceneRenderer
    {
    public:
        explicit ThumbnailSceneRenderer(TextureCube& environmentMap);
        ~ThumbnailSceneRenderer();
        Scene& getScene() noexcept { return *mScene; }
        void frameBounds(const Spheref& bounds);
        void update();
        std::future<std::optional<std::vector<uint8_t>>> render();

    private:
        Scene* mScene = nullptr;
        GCScopeRoot mSceneRoot;
        RenderTarget* mRenderTarget = nullptr;
        GCScopeRoot mRenderTargetRoot;
        EditorCamera mCamera;
    };
}
