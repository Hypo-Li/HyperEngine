#include "PluginManager.h"

#include "../Common/LogSystem.h"

#include <Platform/DynamicLibrary.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <system_error>
#include <utility>

namespace hyp
{
    namespace
    {
#ifdef _WIN32
        constexpr const char* kPluginExtension = ".dll";
#else
        constexpr const char* kPluginExtension = ".so";
#endif
        constexpr const char* kManifestFileName = "plugin.json";
    }

    struct PluginManager::Capability
    {
        std::string kind;
        uint32_t version = 0;
        std::vector<std::string> keys;
    };

    struct PluginManager::Plugin
    {
        enum class State
        {
            Unloaded,
            Loaded,
            Failed,
        };

        std::string name;
        std::filesystem::path libraryPath;
        std::vector<Capability> capabilities;
        bool loadAtStartup = false;
        State state = State::Unloaded;
        std::string error;
        DynamicLibrary library;
        PluginUnloadFn unload = nullptr;
        PluginHost host{};
        std::vector<InterfaceRecord> registered;
    };

    PluginManager& PluginManager::get()
    {
        static PluginManager instance;
        return instance;
    }

    PluginManager::PluginManager() :
        mInterfaces(std::make_shared<const InterfaceList>())
    {
    }

    PluginManager::~PluginManager()
    {
        shutdown();
    }

    bool PluginManager::registerInterface(const PluginHost* host, const char* kind, uint32_t kindVersion, void* object)
    {
        if (!host || !host->context || !kind || !object)
            return false;

        auto* plugin = static_cast<Plugin*>(host->context);
        plugin->registered.push_back(InterfaceRecord{ kind, kindVersion, object, plugin });
        return true;
    }

    bool PluginManager::provides(const Plugin& plugin, std::string_view kind, std::string_view key)
    {
        for (const Capability& capability : plugin.capabilities)
        {
            if (capability.kind != kind)
                continue;
            if (key.empty() || capability.keys.empty() || std::find(capability.keys.begin(), capability.keys.end(), key) != capability.keys.end())
                return true;
        }
        return false;
    }

    std::unique_ptr<PluginManager::Plugin> PluginManager::parseManifest(const std::filesystem::path& pluginDir, std::string& error)
    {
        const std::string folderName = pluginDir.filename().string();

        std::ifstream stream(pluginDir / kManifestFileName);
        if (!stream)
        {
            error = "cannot open plugin.json";
            return nullptr;
        }

        try
        {
            const nlohmann::json json = nlohmann::json::parse(stream);
            if (json.value("name", std::string()) != folderName)
            {
                error = "name in plugin.json does not match the folder name";
                return nullptr;
            }

            auto plugin = std::make_unique<Plugin>();
            plugin->name = folderName;
            plugin->loadAtStartup = json.value("loadAtStartup", false);

            std::filesystem::path libraryName = pluginDir.filename();
            libraryName += kPluginExtension;
            plugin->libraryPath = pluginDir / libraryName;

            const uint32_t apiVersion = json.value("apiVersion", 0u);
            if (apiVersion != kPluginApiVersion)
            {
                plugin->state = Plugin::State::Failed;
                plugin->error = "unsupported apiVersion " + std::to_string(apiVersion);
            }

            if (const auto it = json.find("provides"); it != json.end())
            {
                for (const nlohmann::json& item : *it)
                {
                    Capability capability;
                    capability.kind = item.at("kind").get<std::string>();
                    capability.version = item.at("version").get<uint32_t>();
                    if (const auto keys = item.find("keys"); keys != item.end())
                        capability.keys = keys->get<std::vector<std::string>>();
                    plugin->capabilities.push_back(std::move(capability));
                }
            }
            return plugin;
        }
        catch (const nlohmann::json::exception& exception)
        {
            error = exception.what();
            return nullptr;
        }
    }

    PluginManager::Plugin* PluginManager::findPlugin(std::string_view name)
    {
        for (const std::unique_ptr<Plugin>& plugin : mPlugins)
        {
            if (plugin->name == name)
                return plugin.get();
        }
        return nullptr;
    }

    std::shared_ptr<const PluginManager::InterfaceList> PluginManager::getInterfaces() const
    {
        std::lock_guard lock(mInterfacesMutex);
        return mInterfaces;
    }

    void PluginManager::publishInterfaces(std::shared_ptr<const InterfaceList> interfaces)
    {
        std::lock_guard lock(mInterfacesMutex);
        mInterfaces = std::move(interfaces);
    }

    size_t PluginManager::scanDirectory(const std::filesystem::path& directory)
    {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec))
        {
            LOG_INFO("Plugin directory does not exist: {}", directory.string());
            return 0;
        }

        std::vector<std::filesystem::path> pluginDirs;
        for (const auto& entry : std::filesystem::directory_iterator(directory, ec))
        {
            if (entry.is_directory(ec) && std::filesystem::exists(entry.path() / kManifestFileName, ec))
                pluginDirs.push_back(entry.path());
        }
        std::sort(pluginDirs.begin(), pluginDirs.end());

        std::lock_guard lock(mMutex);
        size_t discovered = 0;
        for (const std::filesystem::path& pluginDir : pluginDirs)
        {
            const std::string folderName = pluginDir.filename().string();
            if (findPlugin(folderName))
                continue;

            std::string error;
            std::unique_ptr<Plugin> plugin = parseManifest(pluginDir, error);
            if (!plugin)
            {
                LOG_WARN("Invalid plugin manifest: {} ({})", folderName, error);
                continue;
            }
            if (plugin->state == Plugin::State::Failed)
                LOG_WARN("Plugin unavailable: {} ({})", folderName, plugin->error);

            mPlugins.push_back(std::move(plugin));
            ++discovered;
        }
        LOG_INFO("Plugin directory {}: {} plugin(s) found", directory.string(), discovered);
        return discovered;
    }

    bool PluginManager::loadLocked(Plugin& plugin)
    {
        if (plugin.state == Plugin::State::Loaded)
            return true;
        if (plugin.state == Plugin::State::Failed)
            return false;

        auto fail = [&plugin](std::string message)
        {
            plugin.state = Plugin::State::Failed;
            plugin.error = std::move(message);
            plugin.registered.clear();
            plugin.library.unload();
            LOG_WARN("Failed to load plugin: {} ({})", plugin.name, plugin.error);
            return false;
        };

        std::string loadError;
        if (!plugin.library.load(plugin.libraryPath, &loadError))
            return fail(std::move(loadError));

        const auto loadFn = reinterpret_cast<PluginLoadFn>(plugin.library.findSymbol(kPluginLoadSymbol));
        if (!loadFn)
            return fail(std::string("missing entry point ") + kPluginLoadSymbol);
        plugin.unload = reinterpret_cast<PluginUnloadFn>(plugin.library.findSymbol(kPluginUnloadSymbol));

        plugin.host.structSize = sizeof(PluginHost);
        plugin.host.apiVersion = kPluginApiVersion;
        plugin.host.context = &plugin;
        plugin.host.registerInterface = &PluginManager::registerInterface;

        if (!loadFn(&plugin.host))
            return fail(std::string(kPluginLoadSymbol) + " returned false");

        for (const Capability& capability : plugin.capabilities)
        {
            const bool registered = std::any_of(plugin.registered.begin(), plugin.registered.end(), [&capability](const InterfaceRecord& record)
            {
                return record.kind == capability.kind && record.version == capability.version;
            });
            if (!registered)
                LOG_WARN("Plugin {} declares {} (version {}) in its manifest but registered no matching interface", plugin.name, capability.kind, capability.version);
        }

        auto next = std::make_shared<InterfaceList>(*getInterfaces());
        next->insert(next->end(), plugin.registered.begin(), plugin.registered.end());
        publishInterfaces(std::move(next));

        plugin.state = Plugin::State::Loaded;
        mLoadOrder.push_back(&plugin);
        LOG_INFO("Plugin loaded: {}", plugin.name);
        return true;
    }

    void PluginManager::loadStartupPlugins()
    {
        std::lock_guard lock(mMutex);
        for (const std::unique_ptr<Plugin>& plugin : mPlugins)
        {
            if (plugin->loadAtStartup)
                loadLocked(*plugin);
        }
    }

    bool PluginManager::ensureLoaded(std::string_view name)
    {
        std::lock_guard lock(mMutex);
        Plugin* plugin = findPlugin(name);
        if (!plugin)
        {
            LOG_WARN("Plugin not found: {}", name);
            return false;
        }
        return loadLocked(*plugin);
    }

    size_t PluginManager::request(std::string_view kind, std::string_view key)
    {
        std::lock_guard lock(mMutex);
        size_t matched = 0;
        size_t available = 0;
        for (const std::unique_ptr<Plugin>& plugin : mPlugins)
        {
            if (!provides(*plugin, kind, key))
                continue;
            ++matched;
            if (loadLocked(*plugin))
                ++available;
        }

        if (matched == 0 && mReportedMissing.insert(std::string(kind) + ":" + std::string(key)).second)
        {
            const std::string_view shownKey = key.empty() ? std::string_view("<any>") : key;
            LOG_WARN("No plugin provides {} (key: {})", kind, shownKey);
        }
        return available;
    }

    void PluginManager::shutdown()
    {
        std::lock_guard lock(mMutex);
        while (!mLoadOrder.empty())
        {
            Plugin& plugin = *mLoadOrder.back();
            mLoadOrder.pop_back();

            if (plugin.unload)
                plugin.unload();

            auto remaining = std::make_shared<InterfaceList>();
            for (const InterfaceRecord& record : *getInterfaces())
            {
                if (record.owner != &plugin)
                    remaining->push_back(record);
            }
            publishInterfaces(std::move(remaining));

            plugin.library.unload();
        }
        mPlugins.clear();
        mReportedMissing.clear();
    }

    void PluginManager::visitInterfaces(std::string_view kind, uint32_t kindVersion, const InterfaceVisitor& visitor) const
    {
        const std::shared_ptr<const InterfaceList> interfaces = getInterfaces();
        for (const InterfaceRecord& record : *interfaces)
        {
            if (record.version == kindVersion && record.kind == kind && visitor(record.object))
                return;
        }
    }
}
