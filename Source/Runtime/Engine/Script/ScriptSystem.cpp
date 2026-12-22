#include "ScriptSystem.h"
#include "../Component/Script/ScriptExecutor.h"
#include "../Framework/Scene.h"

#include <algorithm>
#include <cassert>

namespace hyp
{
    namespace
    {
        std::span<const ScriptExecutor* const> singleExecutorSpan(const ScriptExecutor*& executor)
        {
            return { &executor, 1 };
        }
    }

    ScriptSystem::ScriptSystem(const Scene* scene) noexcept
        : mScene(scene)
    {
        assert(scene);
    }

    void ScriptSystem::setBackend(IScriptBackend* backend)
    {
        if (mBackend == backend)
            return;

        if (mPlaying && mBackend)
        {
            const Executors batch = makeReverseBatch();
            if (!batch.empty())
                mBackend->onEndPlay(mScene, batch);
        }

        mBackend = backend;

        if (mPlaying && mBackend)
        {
            const Executors batch = makeForwardBatch();
            if (!batch.empty())
                mBackend->onBeginPlay(mScene, batch);
        }
    }

    void ScriptSystem::registerExecutor(const ScriptExecutor* executor)
    {
        assert(executor);
        for (const Executors& group : mExecutorsByTickGroup)
            assert(std::find(group.begin(), group.end(), executor) == group.end());

        insertExecutor(executor);

        if (mPlaying && mBackend)
            mBackend->onBeginPlay(mScene, singleExecutorSpan(executor));

        // onBeginPlay may change the requested script group while Component::doRegister()
        // still reports Pending_Register. Reconcile from the executor's authoritative value
        // after the callback instead of making Pending_Register setters touch this registry.
        reinsertExecutor(executor);
    }

    void ScriptSystem::unregisterExecutor(const ScriptExecutor* executor)
    {
        assert(executor);

        if (mPlaying && mBackend)
            mBackend->onEndPlay(mScene, singleExecutorSpan(executor));

        for (Executors& group : mExecutorsByTickGroup)
            std::erase(group, executor);
        std::erase(mPendingScheduleChanges, executor);
        mPlayingObjects.releaseScope(executor->getHandle());
    }

    void ScriptSystem::onExecutorScheduleChanged(const ScriptExecutor* executor)
    {
        assert(executor);
        if (mTicking)
        {
            if (std::find(mPendingScheduleChanges.begin(), mPendingScheduleChanges.end(), executor)
                == mPendingScheduleChanges.end())
            {
                mPendingScheduleChanges.emplace_back(executor);
            }
            return;
        }

        reinsertExecutor(executor);
    }

    void ScriptSystem::onBeginPlay()
    {
        assert(!mPlaying);
        mPlaying = true;
        if (!mBackend)
            return;

        const Executors batch = makeForwardBatch();
        if (!batch.empty())
            mBackend->onBeginPlay(mScene, batch);
    }

    void ScriptSystem::beginTick()
    {
        assert(!mTicking);
        applyPendingScheduleChanges();
        mTicking = true;
    }

    void ScriptSystem::tick(TickGroup group, float deltaTime)
    {
        assert(mTicking);
        if (!mPlaying || !mBackend)
            return;

        Executors& executors = mExecutorsByTickGroup[static_cast<size_t>(group)];
        if (!executors.empty())
            mBackend->onTick(mScene, group, deltaTime, executors);
    }

    void ScriptSystem::fixedTick(float fixedDeltaTime)
    {
        assert(mTicking);
        if (!mPlaying || !mBackend)
            return;

        const Executors batch = makeForwardBatch();
        if (!batch.empty())
            mBackend->onFixedTick(mScene, fixedDeltaTime, batch);
    }

    void ScriptSystem::endTick() noexcept
    {
        assert(mTicking);
        mTicking = false;
    }

    void ScriptSystem::onEndPlay()
    {
        assert(mPlaying);
        mPlaying = false;

        const Executors batch = makeReverseBatch();
        if (mBackend && !batch.empty())
            mBackend->onEndPlay(mScene, batch);
        mPlayingObjects.releaseAll();
    }

    void ScriptSystem::onTriggerEvents(std::span<const ScriptTriggerEvent> events)
    {
        if (mPlaying && mBackend && !events.empty())
            mBackend->onTriggerEvents(mScene, events);
    }

    ScriptSystem::Executors ScriptSystem::makeForwardBatch() const
    {
        Executors batch;
        for (const Executors& group : mExecutorsByTickGroup)
            batch.insert(batch.end(), group.begin(), group.end());
        return batch;
    }

    ScriptSystem::Executors ScriptSystem::makeReverseBatch() const
    {
        Executors batch = makeForwardBatch();
        std::reverse(batch.begin(), batch.end());
        return batch;
    }

    void ScriptSystem::insertExecutor(const ScriptExecutor* executor)
    {
        Executors& group = mExecutorsByTickGroup[static_cast<size_t>(executor->getScriptTickGroup())];
        const int32_t order = executor->getExecutionOrder();
        const auto position = std::find_if(group.rbegin(), group.rend(),
            [order](const ScriptExecutor* other) { return other->getExecutionOrder() <= order; });
        group.insert(position.base(), executor);
    }

    void ScriptSystem::reinsertExecutor(const ScriptExecutor* executor)
    {
        for (Executors& group : mExecutorsByTickGroup)
            std::erase(group, executor);

        insertExecutor(executor);
    }

    void ScriptSystem::applyPendingScheduleChanges()
    {
        Executors changes = std::move(mPendingScheduleChanges);
        mPendingScheduleChanges.clear();
        for (const ScriptExecutor* executor : changes)
            reinsertExecutor(executor);
    }
}
