#include "McpServer.h"

#include <Core/Common/LogSystem.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <algorithm>
#include <chrono>
#include <deque>
#include <fstream>
#include <future>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace hyp::ed
{
    using Json = nlohmann::json;

    namespace
    {
        Json errorResponse(const Json& id, int code, const std::string& message)
        {
            return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
        }

        Json toolResult(const Json& result, bool error = false)
        {
            return {{"content", Json::array({{{"type", "text"}, {"text", result.dump()}}})}, {"isError", error}};
        }

        bool validateSchema(const Json& schema)
        {
            if (!schema.is_object() || !schema.contains("type") || schema["type"] != "object" ||
                !schema.contains("properties") || !schema["properties"].is_object() ||
                !schema.contains("additionalProperties") || schema["additionalProperties"] != false)
                return false;
            for (auto it = schema.begin(); it != schema.end(); ++it)
                if (it.key() != "type" && it.key() != "properties" && it.key() != "required" && it.key() != "additionalProperties")
                    return false;
            for (const auto& property : schema["properties"].items())
            {
                if (!property.value().is_object() || !property.value().contains("type") ||
                    !property.value()["type"].is_string())
                    return false;
                const auto type = property.value()["type"].get<std::string>();
                if (type == "array")
                {
                    if (property.value().size() != 4 || property.value().value("minItems", 0) != 3 ||
                        property.value().value("maxItems", 0) != 3 ||
                        property.value().value("items", Json::object()) != Json{{"type", "number"}})
                        return false;
                }
                else if (property.value().size() != 1 ||
                    (type != "string" && type != "number" && type != "integer"))
                    return false;
            }
            if (schema.contains("required"))
            {
                if (!schema["required"].is_array())
                    return false;
                std::set<std::string> required;
                for (const auto& name : schema["required"])
                    if (!name.is_string() || !schema["properties"].contains(name.get<std::string>()) ||
                        !required.insert(name.get<std::string>()).second)
                        return false;
            }
            return true;
        }

        bool validateArguments(const Json& schema, const Json& arguments)
        {
            if (!arguments.is_object())
                return false;
            if (schema.contains("required"))
                for (const auto& name : schema["required"])
                    if (!arguments.contains(name.get<std::string>()))
                        return false;
            for (const auto& argument : arguments.items())
            {
                if (!schema["properties"].contains(argument.key()))
                    return false;
                const auto type = schema["properties"][argument.key()]["type"].get<std::string>();
                const Json& value = argument.value();
                if ((type == "string" && !value.is_string()) ||
                    (type == "number" && !value.is_number()) ||
                    (type == "integer" && !value.is_number_integer()) ||
                    (type == "array" && (!value.is_array() || value.size() != 3 ||
                        !std::all_of(value.begin(), value.end(), [](const Json& item) { return item.is_number(); }))))
                    return false;
            }
            return true;
        }

        bool matchesHandler(const Json& schema, const McpServer::Handler& handler)
        {
            if (static_cast<bool>(handler.execute) == static_cast<bool>(handler.executeAsync))
                return false;
            std::set<std::string> expectedRequired(handler.requiredArguments.begin(), handler.requiredArguments.end());
            std::set<std::string> expectedProperties = expectedRequired;
            expectedProperties.insert(handler.optionalArguments.begin(), handler.optionalArguments.end());
            if (expectedRequired.size() != handler.requiredArguments.size() ||
                expectedProperties.size() != handler.requiredArguments.size() + handler.optionalArguments.size() ||
                schema["properties"].size() != expectedProperties.size())
                return false;
            for (const auto& name : expectedProperties)
                if (!schema["properties"].contains(name))
                    return false;
            std::set<std::string> required;
            if (schema.contains("required"))
                for (const auto& name : schema["required"])
                    required.insert(name.get<std::string>());
            return required == expectedRequired;
        }
    }

    struct McpServer::Impl
    {
        struct Request
        {
            std::string name;
            Json arguments;
            std::promise<Json> result;
            std::atomic<bool> completed = false;

            void complete(const Json& value)
            {
                if (!completed.exchange(true))
                    result.set_value(value);
            }
        };

        Impl(std::filesystem::path path, Handlers callbacks)
            : toolsPath(std::move(path)), handlers(std::move(callbacks)) {}

        std::filesystem::path toolsPath;
        Handlers handlers;
        Json tools;
        std::unordered_map<std::string, Json> schemas;
        std::unique_ptr<httplib::Server> server;
        std::thread thread;
        std::atomic<bool> finished = false;
        std::mutex mutex;
        std::deque<std::shared_ptr<Request>> pending;
        std::vector<std::shared_ptr<Request>> active;
        bool stopping = false;
        std::string address = "127.0.0.1";
        int port = 8765;
        std::string error;

        Json call(const std::string& name, const Json& arguments)
        {
            auto request = std::make_shared<Request>();
            request->name = name;
            request->arguments = arguments;
            auto result = request->result.get_future();
            {
                std::lock_guard lock(mutex);
                if (stopping || pending.size() + active.size() >= 32)
                    return toolResult({{"error", "Server is stopping or the request queue is full."}}, true);
                pending.push_back(request);
            }
            if (handlers.at(name).executeAsync && result.wait_for(std::chrono::seconds(60)) != std::future_status::ready)
            {
                LOG_WARN("MCP tool '{}' timed out.", name);
                request->complete(toolResult({{"error", "Tool request timed out."}}, true));
            }
            return result.get();
        }

        bool validateHostAndOrigin(const httplib::Request& request) const
        {
            const std::string host = request.get_header_value("Host");
            const std::string portText = std::to_string(port);
            if (host != "127.0.0.1:" + portText && host != "localhost:" + portText)
                return false;
            if (request.has_header("Origin"))
            {
                const auto origin = request.get_header_value("Origin");
                if (origin != "http://127.0.0.1:" + portText && origin != "http://localhost:" + portText)
                    return false;
            }
            return true;
        }

        void respond(const httplib::Request& request, httplib::Response& response)
        {
            if (!validateHostAndOrigin(request))
            {
                response.status = 403;
                return;
            }
            const auto version = request.get_header_value("MCP-Protocol-Version");
            if (!version.empty() && version != "2025-03-26" && version != "2025-06-18" && version != "2025-11-25")
            {
                response.status = 400;
                return;
            }
            Json message = Json::parse(request.body, nullptr, false);
            if (message.is_discarded())
            {
                response.status = 400;
                response.set_content(errorResponse(nullptr, -32700, "Parse error").dump(), "application/json");
                return;
            }
            if (!message.is_object() || message.value("jsonrpc", "") != "2.0" || !message.contains("method") || !message["method"].is_string())
            {
                response.status = 400;
                response.set_content(errorResponse(nullptr, -32600, "Invalid request").dump(), "application/json");
                return;
            }
            const std::string method = message["method"];
            if (!message.contains("id"))
            {
                response.status = 202;
                return;
            }
            const Json id = message["id"];
            Json result;
            if (method == "initialize")
            {
                const auto params = message.value("params", Json::object());
                std::string requested = params.is_object() ? params.value("protocolVersion", "2025-11-25") : "2025-11-25";
                if (requested != "2025-03-26" && requested != "2025-06-18" && requested != "2025-11-25")
                    requested = "2025-11-25";
                result = {{"protocolVersion", requested}, {"capabilities", {{"tools", Json::object()}}},
                    {"serverInfo", {{"name", "HyperEngine Editor"}, {"version", "0.1.0"}}}};
            }
            else if (method == "ping")
                result = Json::object();
            else if (method == "tools/list")
                result = {{"tools", tools}};
            else if (method == "tools/call")
            {
                const auto params = message.value("params", Json::object());
                if (!params.is_object() || !params.contains("name") || !params["name"].is_string() ||
                    (params.contains("arguments") && !params["arguments"].is_object()))
                {
                    response.set_content(errorResponse(id, -32602, "Invalid tool arguments").dump(), "application/json");
                    return;
                }
                const std::string name = params["name"];
                const Json arguments = params.value("arguments", Json::object());
                const auto schema = schemas.find(name);
                if (schema == schemas.end())
                {
                    response.set_content(errorResponse(id, -32602, "Unknown tool").dump(), "application/json");
                    return;
                }
                if (!validateArguments(schema->second, arguments))
                {
                    response.set_content(errorResponse(id, -32602, "Invalid tool arguments").dump(), "application/json");
                    return;
                }
                result = call(name, arguments);
            }
            else
            {
                response.set_content(errorResponse(id, -32601, "Method not found").dump(), "application/json");
                return;
            }
            response.set_content(Json({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}}).dump(), "application/json");
        }
    };

    McpServer::McpServer(std::filesystem::path toolsPath, Handlers handlers)
        : mImpl(std::make_unique<Impl>(std::move(toolsPath), std::move(handlers))) {}
    McpServer::~McpServer() { shutdown(); }

    Json McpServer::imageResult(std::span<const uint8_t> image, const std::string& mimeType, const std::string& description)
    {
        static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string encoded;
        encoded.reserve(((image.size() + 2) / 3) * 4);
        for (size_t i = 0; i < image.size(); i += 3)
        {
            const uint32_t value = (uint32_t(image[i]) << 16) |
                (i + 1 < image.size() ? uint32_t(image[i + 1]) << 8 : 0) |
                (i + 2 < image.size() ? uint32_t(image[i + 2]) : 0);
            encoded.push_back(alphabet[(value >> 18) & 63]);
            encoded.push_back(alphabet[(value >> 12) & 63]);
            encoded.push_back(i + 1 < image.size() ? alphabet[(value >> 6) & 63] : '=');
            encoded.push_back(i + 2 < image.size() ? alphabet[value & 63] : '=');
        }
        return {{"content", Json::array({{{"type", "text"}, {"text", description}},
            {{"type", "image"}, {"mimeType", mimeType}, {"data", std::move(encoded)}}})}, {"isError", false}};
    }

    bool McpServer::start(const std::string& address, int port)
    {
        mImpl->error.clear();
        if (isRunning())
        {
            mImpl->error = "Stop the server before changing its settings.";
            return false;
        }
        if ((address != "127.0.0.1" && address != "localhost") || port < 1 || port > 65535)
        {
            mImpl->error = "Use a local address (127.0.0.1 or localhost) and a port from 1 to 65535.";
            return false;
        }
        shutdown();
        try
        {
            std::ifstream file(mImpl->toolsPath, std::ios::binary);
            if (!file)
                throw std::runtime_error("Cannot open tool definitions");
            Json tools = Json::parse(file);
            if (!tools.is_array() || tools.size() != mImpl->handlers.size())
                throw std::runtime_error("Tool definitions do not match registered handlers");
            std::unordered_map<std::string, Json> schemas;
            for (const auto& tool : tools)
            {
                if (!tool.is_object() || !tool.contains("name") || !tool["name"].is_string() ||
                    !tool.contains("description") || !tool["description"].is_string() ||
                    !tool.contains("inputSchema") || !validateSchema(tool["inputSchema"]))
                    throw std::runtime_error("Invalid tool definition or unsupported input schema");
                const std::string name = tool["name"];
                if (!mImpl->handlers.contains(name) || !matchesHandler(tool["inputSchema"], mImpl->handlers.at(name)) ||
                    !schemas.emplace(name, tool["inputSchema"]).second)
                    throw std::runtime_error("Duplicate tool name or handler/schema mismatch: " + name);
            }
            mImpl->tools = std::move(tools);
            mImpl->schemas = std::move(schemas);
        }
        catch (const std::exception& error)
        {
            mImpl->error = "Failed to load MCP tool definitions: " + std::string(error.what());
            LOG_ERROR("Failed to load MCP tool definitions from '{}': {}", mImpl->toolsPath.string(), error.what());
            return false;
        }
        {
            std::lock_guard lock(mImpl->mutex);
            mImpl->stopping = false;
        }
        mImpl->address = address;
        mImpl->port = port;
        mImpl->finished.store(false);
        mImpl->server = std::make_unique<httplib::Server>();
        mImpl->server->set_payload_max_length(1024 * 1024);
        mImpl->server->set_socket_options([](auto socket) {
#ifdef _WIN32
            const int enabled = 1;
            setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                reinterpret_cast<const char*>(&enabled), sizeof(enabled));
#else
            (void)socket;
#endif
        });
        mImpl->server->Post("/mcp", [this](const httplib::Request& request, httplib::Response& response) {
            try { mImpl->respond(request, response); }
            catch (const std::exception& error) { response.status = 400; response.set_content(error.what(), "text/plain"); }
        });
        mImpl->server->Get("/mcp", [this](const httplib::Request& request, httplib::Response& response) {
            response.status = mImpl->validateHostAndOrigin(request) ? 405 : 403;
        });
        if (!mImpl->server->bind_to_port("127.0.0.1", mImpl->port))
        {
            mImpl->error = "Failed to bind the requested address and port.";
            LOG_ERROR("Failed to bind MCP server on 127.0.0.1:{}.", mImpl->port);
            mImpl->server.reset();
            return false;
        }
        mImpl->thread = std::thread([this] {
            mImpl->server->listen_after_bind();
            mImpl->finished.store(true);
        });
        while (!mImpl->server->is_running() && !mImpl->finished.load())
            std::this_thread::yield();
        if (mImpl->finished.load())
        {
            mImpl->thread.join();
            mImpl->server.reset();
            mImpl->error = "MCP server failed to start.";
            LOG_ERROR("MCP server failed to start.");
            return false;
        }
        LOG_INFO("MCP server listening on 127.0.0.1:{}.", mImpl->port);
        return true;
    }

    void McpServer::update()
    {
        std::deque<std::shared_ptr<Impl::Request>> requests;
        {
            std::lock_guard lock(mImpl->mutex);
            requests.swap(mImpl->pending);
            std::erase_if(mImpl->active, [](const auto& request) { return request->completed.load(); });
            for (const auto& request : requests)
                if (!request->completed.load())
                    mImpl->active.push_back(request);
        }
        for (const auto& request : requests)
        {
            if (request->completed.load())
                continue;
            try
            {
                const auto& handler = mImpl->handlers.at(request->name);
                if (handler.executeAsync)
                    handler.executeAsync(request->arguments,
                        [weak = std::weak_ptr<Impl::Request>(request)](const Json& result) {
                            if (auto request = weak.lock()) request->complete(result);
                        },
                        [weak = std::weak_ptr<Impl::Request>(request)] {
                            auto request = weak.lock();
                            return !request || request->completed.load();
                        });
                else
                    request->complete(handler.execute(request->arguments));
            }
            catch (const std::exception& error)
            {
                LOG_WARN("MCP tool '{}' failed: {}", request->name, error.what());
                request->complete(toolResult({{"error", error.what()}}, true));
            }
        }
    }

    void McpServer::stop()
    {
        shutdown();
        mImpl->error.clear();
    }

    void McpServer::shutdown()
    {
        std::deque<std::shared_ptr<Impl::Request>> requests;
        std::vector<std::shared_ptr<Impl::Request>> active;
        {
            std::lock_guard lock(mImpl->mutex);
            mImpl->stopping = true;
            requests.swap(mImpl->pending);
            active.swap(mImpl->active);
        }
        for (const auto& request : requests)
            request->complete(toolResult({{"error", "Server is stopping."}}, true));
        for (const auto& request : active)
            request->complete(toolResult({{"error", "Server is stopping."}}, true));
        if (mImpl->server)
            mImpl->server->stop();
        if (mImpl->thread.joinable())
            mImpl->thread.join();
        mImpl->server.reset();
    }

    bool McpServer::isRunning() const { return mImpl->server && mImpl->server->is_running(); }

    const std::string& McpServer::getAddress() const { return mImpl->address; }

    int McpServer::getPort() const { return mImpl->port; }

    const std::string& McpServer::getError() const { return mImpl->error; }
}
