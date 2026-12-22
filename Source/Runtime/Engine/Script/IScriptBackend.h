#pragma once

#include "../Framework/Component.h"

#include <span>

namespace hyp
{
    class Collider;
    class Scene;
    class ScriptExecutor;

    struct ScriptTriggerEvent
    {
        const ScriptExecutor* executor = nullptr;
        const Collider* self = nullptr;
        const Collider* other = nullptr;
        bool begin = true;
    };

    class IScriptBackend
    {
    public:
        virtual ~IScriptBackend() = default;

        virtual void onBeginPlay(const Scene* scene,
            std::span<const ScriptExecutor* const> executors) = 0;

        virtual void onTick(const Scene* scene, TickGroup group, float deltaTime,
            std::span<const ScriptExecutor* const> executors) = 0;

        virtual void onFixedTick(const Scene* scene, float fixedDeltaTime,
            std::span<const ScriptExecutor* const> executors) = 0;

        virtual void onEndPlay(const Scene* scene,
            std::span<const ScriptExecutor* const> executors) = 0;

        virtual void onTriggerEvents(const Scene* scene,
            std::span<const ScriptTriggerEvent> events) = 0;
    };
}
