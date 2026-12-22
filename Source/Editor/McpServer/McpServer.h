#pragma once

#include <functional>
#include <filesystem>
#include <memory>
#include <span>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json_fwd.hpp>

namespace hyp::ed
{
    class McpServer
    {
    public:
        struct Handler
        {
            std::function<nlohmann::json(const nlohmann::json&)> execute;
            std::vector<std::string> requiredArguments;
            std::vector<std::string> optionalArguments;
            std::function<void(const nlohmann::json&, std::function<void(const nlohmann::json&)>, std::function<bool()>)> executeAsync;
        };
        using Handlers = std::unordered_map<std::string, Handler>;

        static nlohmann::json imageResult(std::span<const uint8_t> image, const std::string& mimeType, const std::string& description);

        McpServer(std::filesystem::path toolsPath, Handlers handlers);

        ~McpServer();

        McpServer(const McpServer&) = delete;

        McpServer& operator=(const McpServer&) = delete;

        bool start(const std::string& address, int port);

        void update();

        void stop();

        bool isRunning() const;

        const std::string& getAddress() const;

        int getPort() const;

        const std::string& getError() const;

    private:
        void shutdown();

    private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
}
