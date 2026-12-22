#pragma once

#include "Viewport/EditorCamera.h"
#include <Core/Object/GarbageCollector.h>
#include <Engine/Texture/RenderTarget.h>

#include <functional>
#include <future>
#include <optional>
#include <vector>

namespace hyp::ed
{
    class SceneCapture
    {
    public:
        using Completion = std::function<void(std::vector<uint8_t>, const char*)>;

        SceneCapture(Scene& scene, double3 position, float3 forward, float3 up, uint2 extent,
            float fov, float nearPlane, float farPlane, float exposureCompensation,
            Completion complete, std::function<bool()> cancelled);
        ~SceneCapture();

        bool update();
        void render();
        void cancel(const char* reason);

    private:
        RenderTarget* mTarget = nullptr;
        GCScopeRoot mTargetRoot;
        GCScopeRoot mSceneRoot;
        EditorCamera mCamera;
        uint2 mExtent;
        Completion mComplete;
        std::function<bool()> mCancelled;
        std::future<std::optional<std::vector<uint8_t>>> mReadback;
        uint32_t mFrameCount = 0;
    };
}
