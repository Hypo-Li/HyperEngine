#include "SceneVisualization.h"

#include <Engine/Context.h>
#include <Engine/Framework/Component.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Visualization/ComponentVisualizer.h>

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/Proxy/VisualizationProxy.h>

#include <algorithm>

namespace hyp::ed
{
    SceneVisualization::SceneVisualization(Scene& scene) :
        mScene(scene)
    {
    }

    SceneVisualization::~SceneVisualization()
    {
        for (auto& [guid, record] : mRecords)
            destroyProxy(record, mScene.findEntity(guid) == record.entity);
    }

    void SceneVisualization::setSelection(const std::unordered_set<Guid>& selected)
    {
        if (selected == mSelected)
            return;

        for (const Guid& guid : mSelected)
        {
            if (!selected.contains(guid))
                mPendingSync.insert(guid);
        }
        for (const Guid& guid : selected)
        {
            if (!mSelected.contains(guid))
                mPendingSync.insert(guid);
        }
        mSelected = selected;
    }

    void SceneVisualization::update()
    {
        if (mScene.getPlayState() != PlayState::Stopped)
            return;

        if (mSceneChangeVersion != mScene.getChangeVersion())
        {
            reconcile();
            mSceneChangeVersion = mScene.getChangeVersion();
        }

        auto syncGuid = [this](const Guid& guid)
        {
            auto it = mRecords.find(guid);
            if (it != mRecords.end())
                sync(it->second);
        };
        for (const Guid& guid : mSelected)
            syncGuid(guid);
        for (const Guid& guid : mPendingSync)
        {
            if (!mSelected.contains(guid))
                syncGuid(guid);
        }
        mPendingSync.clear();
    }

    void SceneVisualization::onTransformUpdate(const Transform& transform)
    {
        const Entity* entity = static_cast<const Entity*>(transform.getOwner());
        auto it = mRecords.find(entity->getGuid());
        if (it == mRecords.end() || !it->second.proxy.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = it->second.proxy, worldMatrix = transform.getWorldMatrix()](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setWorldMatrix(worldMatrix);
            }
        );
    }

    void SceneVisualization::reconcile()
    {
        ++mReconcileCount;
        for (Entity* const& ref : mScene.getEntities())
        {
            const Entity* entity = ref;
            auto [it, inserted] = mRecords.try_emplace(entity->getGuid());
            Record& record = it->second;
            if (!inserted && record.entity != entity)
            {
                destroyProxy(record, false);
                record = Record{};
                inserted = true;
            }

            record.lastSeenReconcileCount = mReconcileCount;
            if (inserted || record.changeVersion != entity->getChangeVersion())
            {
                record.entity = entity;
                sync(record);
            }
        }

        for (auto it = mRecords.begin(); it != mRecords.end();)
        {
            if (it->second.lastSeenReconcileCount == mReconcileCount)
            {
                ++it;
                continue;
            }

            destroyProxy(it->second, false);
            it = mRecords.erase(it);
        }
    }

    void SceneVisualization::sync(Record& record)
    {
        const Entity& entity = *record.entity;
        record.changeVersion = entity.getChangeVersion();

        const ComponentVisualizerRegistry& registry = ComponentVisualizerRegistry::get();

        std::vector<VisualizationSlot> slots;
        for (Component* const& component : entity.getAllComponents())
        {
            if (component->getState() != Component::State::Registered)
                continue;

            const ComponentVisualizer* visualizer = registry.find(*component);
            if (!visualizer)
                continue;

            VisualizationSlot& slot = slots.emplace_back();
            slot.component = component->getGuid();
            slot.visualizerIndex = *registry.getVisualizerIndex(component->getClass());
            visualizer->build(*component, slot);
        }

        const bool hasContent = std::any_of(slots.begin(), slots.end(),
            [](const VisualizationSlot& slot) { return !slot.hasOwnVisual || !slot.detailItems.empty(); });
        if (!hasContent)
        {
            destroyProxy(record, true);
            return;
        }

        if (!mSelected.contains(entity.getGuid()))
        {
            for (VisualizationSlot& slot : slots)
                slot.detailItems = VisualizationItems{};
        }

        const bool visible = entity.isEffectivelyVisible();
        auto& renderFrontend = Context::get().getRenderFrontend();
        if (!record.proxy.isValid())
        {
            SceneProxyHandle sceneProxyHandle = mScene.getOrCreateSceneProxy();
            record.proxy = renderFrontend.allocateProxyHandle<ProxyType::Visualization>();
            renderFrontend.enqueueLambda(
                [sceneProxyHandle,
                proxyHandle = record.proxy,
                guid = entity.getGuid(),
                visible,
                worldMatrix = entity.getTransform().getWorldMatrix()](FrameContext& context)
                {
                    auto& proxyManager = context.getProxyManager();
                    SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                    proxyManager.createProxy(proxyHandle, *sceneProxy, VisualizationProxy::Desc{
                        .entity = guid,
                        .visible = visible,
                        .worldMatrix = worldMatrix
                    });
                }
            );
            mScene.registerTransformListener(&entity.getTransform(), this);
        }

        renderFrontend.enqueueLambda(
            [proxyHandle = record.proxy, visible, slots = std::move(slots)](FrameContext& context) mutable
            {
                VisualizationProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setVisible(visible);
                proxy->setSlots(std::move(slots));
            }
        );
    }

    void SceneVisualization::destroyProxy(Record& record, bool unregisterListener)
    {
        if (!record.proxy.isValid())
            return;

        if (unregisterListener)
            mScene.unregisterTransformListener(&record.entity->getTransform(), this);

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [proxyHandle = record.proxy](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(proxyHandle);
            }
        );
        renderFrontend.freeProxyHandle(record.proxy);
        record.proxy.reset();
    }
}
