#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace hyp
{
    struct HttpRequest
    {
        std::string url;
        std::vector<std::pair<std::string, std::string>> headers;
        uint32_t timeoutMs = 30000;
    };

    struct HttpResponse
    {
        int32_t status = 0;
        bool cancelled = false;
        std::string error;
        std::vector<uint8_t> body;
    };

    class HttpClient
    {
    public:
        struct Settings
        {
            uint32_t maxConnections = 64;
            uint32_t maxConnectionsPerHost = 8;
            std::string userAgent;
            std::string proxy;
        };

        // 回调在 IO 线程上执行
        using Callback = std::function<void(HttpResponse&&)>;
        using RequestId = uint64_t;

        explicit HttpClient(const Settings& settings);

        ~HttpClient();

        HttpClient(const HttpClient&) = delete;
        HttpClient& operator=(const HttpClient&) = delete;

        // 回调恰好调用一次, 包括被取消和传输失败
        RequestId submit(HttpRequest request, Callback callback);

        void cancel(RequestId id);

    private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
}
