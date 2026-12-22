#include "ManagedRuntimeHost.h"

#include "ScriptBindingRegistry.h"

#include <string>

namespace hyp::cs
{
    namespace
    {
        constexpr std::string_view kBridgeType =
            "HyperEngine.ScriptRuntimeBridge, HyperEngine";

        std::string toUtf8(const std::filesystem::path& path)
        {
            const std::u8string value = path.u8string();
            return { reinterpret_cast<const char*>(value.data()), value.size() };
        }
    }

    bool ManagedRuntimeHost::initialize(const std::filesystem::path& runtimeConfigPath,
        const std::filesystem::path& managedAssemblyPath,
        const std::filesystem::path& scriptAssemblyPath,
        DotNetError* error)
    {
        mEntryPoints = {};
        mInitialized = false;

        if (!mRuntime.initialize(runtimeConfigPath, error))
            return false;
        mManagedAssembly = mRuntime.loadAssembly(managedAssemblyPath, error);
        if (!mManagedAssembly.isValid())
            return false;

        EntryPoints entryPoints;
        const auto load = [&](std::string_view method, auto& function)
        {
            return mManagedAssembly.getUnmanagedFunction(kBridgeType, method, function, error);
        };
        const bool resolved = load("Initialize", entryPoints.initialize)
            && load("Create", entryPoints.create)
            && load("BeginPlay", entryPoints.beginPlay)
            && load("Tick", entryPoints.tick)
            && load("FixedTick", entryPoints.fixedTick)
            && load("EndPlay", entryPoints.endPlay)
            && load("TriggerEvents", entryPoints.triggerEvents);
        if (!resolved)
            return false;

        const std::string scriptAssemblyPathUtf8 = toUtf8(std::filesystem::absolute(scriptAssemblyPath));
        if (entryPoints.initialize(scriptAssemblyPathUtf8.c_str(),
                reinterpret_cast<void*>(&ScriptBindingRegistry::resolve)) != 0)
        {
            if (error)
            {
                error->code = DotNetErrorCode::Managed_Function_Load_Failed;
                error->message = "CSharpBinding managed bridge could not find a script type.";
            }
            return false;
        }

        mEntryPoints = entryPoints;
        mInitialized = true;
        return true;
    }

    int64_t ManagedRuntimeHost::create(std::string_view assemblyName, std::string_view typeName,
        ObjectHandle owner, std::span<const uint8_t> fieldData) const noexcept
    {
        if (!mInitialized)
            return 0;
        const std::string assemblyNameString(assemblyName);
        const std::string typeNameString(typeName);
        return mEntryPoints.create(assemblyNameString.c_str(), typeNameString.c_str(), owner,
            fieldData.data(), static_cast<int32_t>(fieldData.size()));
    }

    void ManagedRuntimeHost::beginPlay(std::span<const int64_t> instances) const noexcept
    {
        if (mInitialized && !instances.empty())
            mEntryPoints.beginPlay(instances.data(), static_cast<int32_t>(instances.size()));
    }

    void ManagedRuntimeHost::tick(std::span<const int64_t> instances, float deltaTime) const noexcept
    {
        if (mInitialized && !instances.empty())
            mEntryPoints.tick(instances.data(), static_cast<int32_t>(instances.size()), deltaTime);
    }

    void ManagedRuntimeHost::fixedTick(std::span<const int64_t> instances, float fixedDeltaTime) const noexcept
    {
        if (mInitialized && !instances.empty())
            mEntryPoints.fixedTick(instances.data(), static_cast<int32_t>(instances.size()), fixedDeltaTime);
    }

    void ManagedRuntimeHost::endPlay(std::span<const int64_t> instances) const noexcept
    {
        if (mInitialized && !instances.empty())
            mEntryPoints.endPlay(instances.data(), static_cast<int32_t>(instances.size()));
    }

    void ManagedRuntimeHost::triggerEvents(std::span<const ScriptTriggerEventWire> events) const noexcept
    {
        if (mInitialized && !events.empty())
            mEntryPoints.triggerEvents(events.data(), static_cast<int32_t>(events.size()));
    }
}
