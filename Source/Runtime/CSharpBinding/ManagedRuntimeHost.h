#pragma once

#include <DotNetRuntime/DotNetAssembly.h>
#include <DotNetRuntime/DotNetRuntime.h>
#include <Core/Object/ObjectDefines.h>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace hyp::cs
{
    static_assert(sizeof(ObjectHandle) == 16, "ObjectHandle must match the managed ObjectHandle layout.");

    struct ScriptTriggerEventWire
    {
        int64_t instance = 0;
        ObjectHandle self;
        ObjectHandle other;
        int32_t begin = 0;
    };
    static_assert(sizeof(ScriptTriggerEventWire) == 48, "ScriptTriggerEventWire must match the managed TriggerEventWire layout.");

    class ManagedRuntimeHost final
    {
    public:
        bool initialize(const std::filesystem::path& runtimeConfigPath,
            const std::filesystem::path& managedAssemblyPath,
            const std::filesystem::path& scriptAssemblyPath,
            DotNetError* error = nullptr);

        bool isInitialized() const noexcept
        {
            return mInitialized;
        }

        int64_t create(std::string_view assemblyName, std::string_view typeName, ObjectHandle owner,
            std::span<const uint8_t> fieldData) const noexcept;
        void beginPlay(std::span<const int64_t> instances) const noexcept;
        void tick(std::span<const int64_t> instances, float deltaTime) const noexcept;
        void fixedTick(std::span<const int64_t> instances, float fixedDeltaTime) const noexcept;
        void endPlay(std::span<const int64_t> instances) const noexcept;
        void triggerEvents(std::span<const ScriptTriggerEventWire> events) const noexcept;

    private:
        struct EntryPoints
        {
            int(*initialize)(const char*, void*) = nullptr;
            int64_t(*create)(const char*, const char*, ObjectHandle, const uint8_t*, int32_t) = nullptr;
            void(*beginPlay)(const int64_t*, int32_t) = nullptr;
            void(*tick)(const int64_t*, int32_t, float) = nullptr;
            void(*fixedTick)(const int64_t*, int32_t, float) = nullptr;
            void(*endPlay)(const int64_t*, int32_t) = nullptr;
            void(*triggerEvents)(const ScriptTriggerEventWire*, int32_t) = nullptr;
        };

        DotNetRuntime mRuntime;
        DotNetAssembly mManagedAssembly;
        EntryPoints mEntryPoints;
        bool mInitialized = false;
    };
}
