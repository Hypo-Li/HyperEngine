#include "CSharpBindingBackend.h"
#include "ScriptFieldWire.h"

#include <Engine/Component/Collider/Collider.h>
#include <Engine/Component/Script/ScriptExecutor.h>

namespace hyp::cs
{
    CSharpBindingBackend::~CSharpBindingBackend()
    {
        std::vector<int64_t> instances;
        instances.reserve(mInstances.size());
        for (const auto& [executor, instance] : mInstances)
            instances.push_back(instance);
        mRuntime.endPlay(instances);
    }

    bool CSharpBindingBackend::initialize(const std::filesystem::path& runtimeConfigPath,
        const std::filesystem::path& managedAssemblyPath,
        const std::filesystem::path& scriptAssemblyPath, DotNetError* error)
    {
        mInstances.clear();
        return mRuntime.initialize(runtimeConfigPath, managedAssemblyPath, scriptAssemblyPath, error);
    }

    bool CSharpBindingBackend::isInitialized() const noexcept
    {
        return mRuntime.isInitialized();
    }

    void CSharpBindingBackend::onBeginPlay(const Scene*,
        std::span<const ScriptExecutor* const> executors)
    {
        if (!isInitialized())
            return;

        std::vector<int64_t> created;
        created.reserve(executors.size());
        for (const ScriptExecutor* executor : executors)
        {
            const Script* script = executor ? executor->getScript() : nullptr;
            if (!script)
                continue;

            const std::vector<uint8_t> fieldData = serializeFieldOverrides(executor->getFieldOverrides());
            const int64_t instance = mRuntime.create(script->getAssemblyName().toStringView(),
                executor->getResolvedTypeName().toStringView(), executor->getHandle(), fieldData);
            if (instance == 0)
                continue;
            mInstances[executor] = instance;
            created.push_back(instance);
        }
        mRuntime.beginPlay(created);
    }

    void CSharpBindingBackend::onTick(const Scene*, TickGroup,
        float deltaTime, std::span<const ScriptExecutor* const> executors)
    {
        if (!isInitialized())
            return;
        mRuntime.tick(findInstances(executors), deltaTime);
    }

    void CSharpBindingBackend::onFixedTick(const Scene*, float fixedDeltaTime,
        std::span<const ScriptExecutor* const> executors)
    {
        if (!isInitialized())
            return;
        mRuntime.fixedTick(findInstances(executors), fixedDeltaTime);
    }

    void CSharpBindingBackend::onEndPlay(const Scene*,
        std::span<const ScriptExecutor* const> executors)
    {
        if (!isInitialized())
            return;
        mRuntime.endPlay(findInstances(executors));
        for (const ScriptExecutor* executor : executors)
            mInstances.erase(executor);
    }

    void CSharpBindingBackend::onTriggerEvents(const Scene*, std::span<const ScriptTriggerEvent> events)
    {
        if (!isInitialized())
            return;

        std::vector<ScriptTriggerEventWire> wires;
        wires.reserve(events.size());
        for (const ScriptTriggerEvent& event : events)
        {
            const auto it = mInstances.find(event.executor);
            if (it == mInstances.end())
                continue;
            wires.push_back({ it->second, event.self->getHandle(), event.other->getHandle(), event.begin ? 1 : 0 });
        }
        mRuntime.triggerEvents(wires);
    }

    std::vector<int64_t> CSharpBindingBackend::findInstances(
        std::span<const ScriptExecutor* const> executors) const
    {
        std::vector<int64_t> instances;
        instances.reserve(executors.size());
        for (const ScriptExecutor* executor : executors)
        {
            const auto it = mInstances.find(executor);
            if (it != mInstances.end())
                instances.push_back(it->second);
        }
        return instances;
    }
}
