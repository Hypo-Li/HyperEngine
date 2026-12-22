#pragma once
#include <Core/Common/Api.h>

#include "IScriptBackend.h"
#include "PlayingObjectTable.h"

#include <array>
#include <span>
#include <vector>

namespace hyp
{
    class Scene;
    class ScriptExecutor;

    class ScriptSystem
    {
    public:
        explicit ScriptSystem(const Scene* scene) noexcept;

        HYP_API void setBackend(IScriptBackend* backend);

        IScriptBackend* getBackend() const noexcept
        {
            return mBackend;
        }

        void registerExecutor(const ScriptExecutor* executor);

        void unregisterExecutor(const ScriptExecutor* executor);

        void onExecutorScheduleChanged(const ScriptExecutor* executor);

        void onBeginPlay();

        void beginTick();

        void tick(TickGroup group, float deltaTime);

        void fixedTick(float fixedDeltaTime);

        void endTick() noexcept;

        void onEndPlay();

        void onTriggerEvents(std::span<const ScriptTriggerEvent> events);

        bool isPlaying() const noexcept
        {
            return mPlaying;
        }

        PlayingObjectTable& getPlayingObjectTable() noexcept
        {
            return mPlayingObjects;
        }

    private:
        static constexpr size_t kTickGroupCount = static_cast<size_t>(TickGroup::Count);
        using Executors = std::vector<const ScriptExecutor*>;

        Executors makeForwardBatch() const;

        Executors makeReverseBatch() const;

        void insertExecutor(const ScriptExecutor* executor);

        void reinsertExecutor(const ScriptExecutor* executor);

        void applyPendingScheduleChanges();

    private:
        const Scene* mScene = nullptr;
        IScriptBackend* mBackend = nullptr;
        PlayingObjectTable mPlayingObjects;
        std::array<Executors, kTickGroupCount> mExecutorsByTickGroup;
        Executors mPendingScheduleChanges;
        bool mPlaying = false;
        bool mTicking = false;
    };
}
