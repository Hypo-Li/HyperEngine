#pragma once
#include <cstdint>

#if defined(_WIN32)
#define HYP_PLUGIN_EXPORT __declspec(dllexport)
#else
#define HYP_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

namespace hyp
{
    inline constexpr uint32_t kPluginApiVersion = 1;

    struct PluginHost
    {
        uint32_t structSize;
        uint32_t apiVersion;
        void* context;
        bool (*registerInterface)(const PluginHost* host, const char* kind, uint32_t kindVersion, void* object);
    };

    using PluginLoadFn = bool (*)(const PluginHost* host);
    using PluginUnloadFn = void (*)();

    inline constexpr const char* kPluginLoadSymbol = "hypPluginLoad";
    inline constexpr const char* kPluginUnloadSymbol = "hypPluginUnload";
}
