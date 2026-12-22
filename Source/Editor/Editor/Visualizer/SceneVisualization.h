#pragma once
#include <Core/Common/Guid.h>
#include <Engine/Framework/Transform.h>
#include <RenderBase/Proxy/ProxyHandle.h>

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace hyp
{
    class Entity;
    class Scene;
}

namespace hyp::ed
{
    class SceneVisualization final : private ITransformListener
    {
    public:
        explicit SceneVisualization(Scene& scene);

        // 必须早于 scene 销毁
        ~SceneVisualization();

        SceneVisualization(const SceneVisualization&) = delete;
        SceneVisualization& operator=(const SceneVisualization&) = delete;

        void setSelection(const std::unordered_set<Guid>& selected);

        // 必须在 Scene::tick() 之前调用, 此时上一帧的 processPending() 已经完成
        void update();

    private:
        struct Record
        {
            const Entity* entity = nullptr;
            VisualizationProxyHandle proxy;
            uint32_t changeVersion = 0;
            uint32_t lastSeenReconcileCount = 0;
        };

        void onTransformUpdate(const Transform& transform) override;

        void reconcile();

        void sync(Record& record);

        // 实体已销毁时 Scene 已经清掉了它 Transform 上的监听, 此时 unregisterListener 必须为 false
        void destroyProxy(Record& record, bool unregisterListener);

    private:
        Scene& mScene;
        std::unordered_map<Guid, Record> mRecords;
        std::unordered_set<Guid> mSelected;
        std::unordered_set<Guid> mPendingSync;
        std::optional<uint32_t> mSceneChangeVersion;
        uint32_t mReconcileCount = 0;
    };
}
