#pragma once
#include <Core/Common/RefCounted.h>
#include <Core/Object/GarbageCollector.h>
#include <Engine/Texture/TextureCube.h>
#include <RenderBase/Proxy/ProxyHandle.h>

#include <cstdint>
#include <memory>

namespace hyp
{
    class Scene;
}

namespace hyp::ed
{
    class PreviewEnvironment
    {
    public:
        PreviewEnvironment() = default;
        ~PreviewEnvironment();

        PreviewEnvironment(const PreviewEnvironment&) = delete;
        PreviewEnvironment& operator=(const PreviewEnvironment&) = delete;

        void attach(Scene& scene);
        void syncWithScene(const Scene& scene);
        // The attached scene must outlive this object or be detached before its destruction.
        void detach();

    private:
        Scene* mAttachedScene = nullptr;
        ProxyHandle mDirLightProxy;
        ProxyHandle mSkyLightProxy;
        TextureCube* mEnvironmentMap = nullptr;
        TextureCube* mSpecularPrefilter = nullptr;
        std::unique_ptr<GCScopeRoot> mEnvironmentMapRoot;
        std::unique_ptr<GCScopeRoot> mSpecularPrefilterRoot;
        uint32_t mLastSceneVersion = 0;
        bool mDirLightVisible = false;
        bool mSkyLightVisible = false;
    };
}
