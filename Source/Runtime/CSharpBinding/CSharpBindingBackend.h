#pragma once

#include "ManagedRuntimeHost.h"

#include <Engine/Script/IScriptBackend.h>

#include <filesystem>
#include <unordered_map>
#include <vector>

namespace hyp::cs
{
    class CSharpBindingBackend final : public IScriptBackend
    {
    public:
        CSharpBindingBackend() = default;
        ~CSharpBindingBackend() override;

        CSharpBindingBackend(const CSharpBindingBackend&) = delete;
        CSharpBindingBackend& operator=(const CSharpBindingBackend&) = delete;

        bool initialize(const std::filesystem::path& runtimeConfigPath,
            const std::filesystem::path& managedAssemblyPath,
            const std::filesystem::path& scriptAssemblyPath,
            DotNetError* error = nullptr);

        bool isInitialized() const noexcept;

        void onBeginPlay(const Scene* scene,
            std::span<const ScriptExecutor* const> executors) override;
        void onTick(const Scene* scene, TickGroup group, float deltaTime,
            std::span<const ScriptExecutor* const> executors) override;
        void onFixedTick(const Scene* scene, float fixedDeltaTime,
            std::span<const ScriptExecutor* const> executors) override;
        void onEndPlay(const Scene* scene,
            std::span<const ScriptExecutor* const> executors) override;
        void onTriggerEvents(const Scene* scene,
            std::span<const ScriptTriggerEvent> events) override;

    private:
        std::vector<int64_t> findInstances(std::span<const ScriptExecutor* const> executors) const;

    private:
        ManagedRuntimeHost mRuntime;
        std::unordered_map<const ScriptExecutor*, int64_t> mInstances;
    };
}
