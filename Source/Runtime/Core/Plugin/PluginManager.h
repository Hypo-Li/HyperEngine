#pragma once
#include "PluginHost.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace hyp
{
    // scanDirectory/loadStartupPlugins/shutdown 只应在启动和退出阶段单线程调用, 其余接口可并发
    class PluginManager
    {
    public:
        // 返回 true 时停止遍历
        using InterfaceVisitor = std::function<bool(void* object)>;

        static PluginManager& get();

        ~PluginManager();

        PluginManager(const PluginManager&) = delete;
        PluginManager& operator=(const PluginManager&) = delete;

        // 只读取各子目录的 plugin.json 建立索引, 不加载任何动态库
        size_t scanDirectory(const std::filesystem::path& directory);

        void loadStartupPlugins();

        bool ensureLoaded(std::string_view name);

        // key 为空表示匹配该类别的全部提供者
        size_t request(std::string_view kind, std::string_view key = {});

        void shutdown();

        void visitInterfaces(std::string_view kind, uint32_t kindVersion, const InterfaceVisitor& visitor) const;

    private:
        struct Capability;
        struct Plugin;

        struct InterfaceRecord
        {
            std::string kind;
            uint32_t version;
            void* object;
            const Plugin* owner;
        };

        using InterfaceList = std::vector<InterfaceRecord>;

        PluginManager();

        static bool registerInterface(const PluginHost* host, const char* kind, uint32_t kindVersion, void* object);

        static bool provides(const Plugin& plugin, std::string_view kind, std::string_view key);

        static std::unique_ptr<Plugin> parseManifest(const std::filesystem::path& pluginDir, std::string& error);

        Plugin* findPlugin(std::string_view name);

        bool loadLocked(Plugin& plugin);

        std::shared_ptr<const InterfaceList> getInterfaces() const;

        void publishInterfaces(std::shared_ptr<const InterfaceList> interfaces);

        std::mutex mMutex;
        std::vector<std::unique_ptr<Plugin>> mPlugins;
        std::vector<Plugin*> mLoadOrder;
        std::unordered_set<std::string> mReportedMissing;

        mutable std::mutex mInterfacesMutex;
        std::shared_ptr<const InterfaceList> mInterfaces;
    };
}
