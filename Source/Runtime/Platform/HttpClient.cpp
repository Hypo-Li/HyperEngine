#include "HttpClient.h"

#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif
#include <curl/curl.h>
#if defined(_WIN32)
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace hyp
{
    namespace
    {
        constexpr long kMaxRedirects = 5;
        constexpr uint32_t kMaxConnectTimeoutMs = 10000;
        constexpr int kPollTimeoutMs = 1000;

        struct CurlGlobal
        {
            CurlGlobal()
            {
                curl_global_init(CURL_GLOBAL_DEFAULT);
            }

            ~CurlGlobal()
            {
                curl_global_cleanup();
            }
        };

        void ensureCurlGlobal()
        {
            static CurlGlobal global;
        }

        size_t writeBody(char* data, size_t size, size_t count, void* userData)
        {
            auto* body = static_cast<std::vector<uint8_t>*>(userData);
            const size_t bytes = size * count;
            const uint8_t* begin = reinterpret_cast<const uint8_t*>(data);
            body->insert(body->end(), begin, begin + bytes);
            return bytes;
        }

        struct SystemProxy
        {
            std::string address;
            std::string noProxy;
        };

#if defined(_WIN32)
        std::string wideToUtf8(const wchar_t* text)
        {
            const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
            if (size <= 1)
                return {};
            std::string result(static_cast<size_t>(size - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
            return result;
        }

        std::vector<std::string> splitTokens(const std::string& text, const char* separators)
        {
            std::vector<std::string> tokens;
            size_t begin = 0;
            while (begin < text.size())
            {
                size_t end = text.find_first_of(separators, begin);
                if (end == std::string::npos)
                    end = text.size();
                if (end > begin)
                    tokens.push_back(text.substr(begin, end - begin));
                begin = end + 1;
            }
            return tokens;
        }

        // 列表要么是 "host:port", 要么是 "http=host:port;https=host:port;socks=host:port"
        std::string pickProxyAddress(const std::string& list, bool https)
        {
            std::string plain;
            std::string http;
            std::string secure;
            std::string socks;
            for (const std::string& token : splitTokens(list, "; "))
            {
                const size_t equals = token.find('=');
                if (equals == std::string::npos)
                {
                    plain = token;
                    continue;
                }

                const std::string key = token.substr(0, equals);
                const std::string value = token.substr(equals + 1);
                if (key == "http")
                    http = value;
                else if (key == "https")
                    secure = value;
                else if (key == "socks")
                    socks = value;
            }

            const std::string& specific = https ? secure : http;
            if (!specific.empty())
                return specific;
            if (!plain.empty())
                return plain;
            return socks.empty() ? std::string() : "socks5h://" + socks;
        }

        // curl 的 NOPROXY 只认域名后缀、IP 和 CIDR, 不认通配符
        std::string convertProxyBypass(const std::string& list)
        {
            std::string result;
            for (std::string& token : splitTokens(list, ";,"))
            {
                if (token == "<local>")
                    continue;
                if (token.starts_with("*."))
                    token.erase(0, 1);
                else if (token.find('*') != std::string::npos)
                    continue;

                if (!result.empty())
                    result += ',';
                result += token;
            }
            return result;
        }

        bool readRegistryString(HKEY key, const wchar_t* name, std::string& out)
        {
            DWORD size = 0;
            if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < sizeof(wchar_t))
                return false;

            std::wstring value(size / sizeof(wchar_t), L'\0');
            if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS)
                return false;
            out = wideToUtf8(value.c_str());
            return true;
        }

        // 只支持固定地址的系统代理, 不支持 PAC 脚本
        SystemProxy querySystemProxy(bool https)
        {
            SystemProxy proxy;
            HKEY key = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0, KEY_READ, &key) != ERROR_SUCCESS)
                return proxy;

            DWORD enabled = 0;
            DWORD enabledSize = sizeof(enabled);
            std::string list;
            if (RegGetValueW(key, nullptr, L"ProxyEnable", RRF_RT_REG_DWORD, nullptr, &enabled, &enabledSize) == ERROR_SUCCESS
                && enabled != 0 && readRegistryString(key, L"ProxyServer", list))
            {
                proxy.address = pickProxyAddress(list, https);
                std::string bypass;
                if (!proxy.address.empty() && readRegistryString(key, L"ProxyOverride", bypass))
                    proxy.noProxy = convertProxyBypass(bypass);
            }
            RegCloseKey(key);
            return proxy;
        }
#else
        SystemProxy querySystemProxy(bool)
        {
            return {};
        }
#endif
    }

    struct HttpClient::Impl
    {
        struct Transfer
        {
            RequestId id = 0;
            HttpRequest request;
            Callback callback;
            CURL* easy = nullptr;
            curl_slist* headers = nullptr;
            std::vector<uint8_t> body;
            char errorBuffer[CURL_ERROR_SIZE] = {};
        };

        explicit Impl(const Settings& settings) :
            settings(settings)
        {
            ensureCurlGlobal();
            multi = curl_multi_init();
            curl_multi_setopt(multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, static_cast<long>(settings.maxConnections));
            curl_multi_setopt(multi, CURLMOPT_MAX_HOST_CONNECTIONS, static_cast<long>(settings.maxConnectionsPerHost));
            curl_multi_setopt(multi, CURLMOPT_PIPELINING, static_cast<long>(CURLPIPE_MULTIPLEX));
            thread = std::thread([this] { run(); });
        }

        ~Impl()
        {
            {
                std::lock_guard lock(mutex);
                stopping = true;
            }
            curl_multi_wakeup(multi);
            thread.join();
            curl_multi_cleanup(multi);
        }

        void run()
        {
            while (true)
            {
                std::vector<std::unique_ptr<Transfer>> newTransfers;
                std::vector<RequestId> cancels;
                bool stop;
                {
                    std::lock_guard lock(mutex);
                    newTransfers.swap(incoming);
                    cancels.swap(cancelRequests);
                    stop = stopping;
                }

                for (std::unique_ptr<Transfer>& transfer : newTransfers)
                {
                    if (stop)
                        deliverCancelled(*transfer);
                    else
                        start(std::move(transfer));
                }

                for (RequestId id : cancels)
                {
                    const auto it = activeById.find(id);
                    if (it != activeById.end())
                        finish(it->second, CURLE_OK, true);
                }

                if (stop)
                    break;

                int running = 0;
                curl_multi_perform(multi, &running);

                int remaining = 0;
                while (CURLMsg* message = curl_multi_info_read(multi, &remaining))
                {
                    if (message->msg == CURLMSG_DONE)
                        finish(message->easy_handle, message->data.result, false);
                }

                curl_multi_poll(multi, nullptr, 0, kPollTimeoutMs, nullptr);
            }

            std::vector<CURL*> pending;
            pending.reserve(active.size());
            for (const auto& entry : active)
                pending.push_back(entry.first);
            for (CURL* easy : pending)
                finish(easy, CURLE_OK, true);
        }

        void start(std::unique_ptr<Transfer> transfer)
        {
            CURL* easy = curl_easy_init();
            if (!easy)
            {
                HttpResponse response;
                response.error = "curl_easy_init failed";
                if (transfer->callback)
                    transfer->callback(std::move(response));
                return;
            }

            transfer->easy = easy;
            const HttpRequest& request = transfer->request;

            curl_easy_setopt(easy, CURLOPT_URL, request.url.c_str());
            curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, writeBody);
            curl_easy_setopt(easy, CURLOPT_WRITEDATA, &transfer->body);
            curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, transfer->errorBuffer);
            curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(easy, CURLOPT_MAXREDIRS, kMaxRedirects);
            curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
            curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, static_cast<long>(CURL_HTTP_VERSION_2TLS));
            curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, static_cast<long>(request.timeoutMs));
            curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(std::min(request.timeoutMs, kMaxConnectTimeoutMs)));
            if (!settings.userAgent.empty())
                curl_easy_setopt(easy, CURLOPT_USERAGENT, settings.userAgent.c_str());
            if (!settings.proxy.empty())
            {
                curl_easy_setopt(easy, CURLOPT_PROXY, settings.proxy.c_str());
            }
            else
            {
                const SystemProxy systemProxy = querySystemProxy(request.url.starts_with("https://"));
                if (!systemProxy.address.empty())
                {
                    curl_easy_setopt(easy, CURLOPT_PROXY, systemProxy.address.c_str());
                    if (!systemProxy.noProxy.empty())
                        curl_easy_setopt(easy, CURLOPT_NOPROXY, systemProxy.noProxy.c_str());
                }
            }

            for (const auto& header : request.headers)
                transfer->headers = curl_slist_append(transfer->headers, (header.first + ": " + header.second).c_str());
            if (transfer->headers)
                curl_easy_setopt(easy, CURLOPT_HTTPHEADER, transfer->headers);

            activeById.emplace(transfer->id, easy);
            active.emplace(easy, std::move(transfer));
            curl_multi_add_handle(multi, easy);
        }

        void finish(CURL* easy, CURLcode result, bool cancelled)
        {
            const auto it = active.find(easy);
            std::unique_ptr<Transfer> transfer = std::move(it->second);
            active.erase(it);
            activeById.erase(transfer->id);
            curl_multi_remove_handle(multi, easy);

            HttpResponse response;
            response.cancelled = cancelled;
            if (!cancelled)
            {
                if (result == CURLE_OK)
                {
                    long status = 0;
                    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
                    response.status = static_cast<int32_t>(status);
                    response.body = std::move(transfer->body);
                }
                else
                {
                    response.error = transfer->errorBuffer[0] ? transfer->errorBuffer : curl_easy_strerror(result);
                }
            }

            curl_easy_cleanup(easy);
            curl_slist_free_all(transfer->headers);

            if (transfer->callback)
                transfer->callback(std::move(response));
        }

        void deliverCancelled(Transfer& transfer)
        {
            HttpResponse response;
            response.cancelled = true;
            if (transfer.callback)
                transfer.callback(std::move(response));
        }

        Settings settings;
        CURLM* multi = nullptr;
        std::atomic<RequestId> nextId{ 1 };

        std::mutex mutex;
        std::vector<std::unique_ptr<Transfer>> incoming;
        std::vector<RequestId> cancelRequests;
        bool stopping = false;

        std::unordered_map<CURL*, std::unique_ptr<Transfer>> active;
        std::unordered_map<RequestId, CURL*> activeById;

        std::thread thread;
    };

    HttpClient::HttpClient(const Settings& settings) :
        mImpl(std::make_unique<Impl>(settings))
    {
    }

    HttpClient::~HttpClient() = default;

    HttpClient::RequestId HttpClient::submit(HttpRequest request, Callback callback)
    {
        auto transfer = std::make_unique<Impl::Transfer>();
        transfer->id = mImpl->nextId.fetch_add(1);
        transfer->request = std::move(request);
        transfer->callback = std::move(callback);
        const RequestId id = transfer->id;
        {
            std::lock_guard lock(mImpl->mutex);
            mImpl->incoming.push_back(std::move(transfer));
        }
        curl_multi_wakeup(mImpl->multi);
        return id;
    }

    void HttpClient::cancel(RequestId id)
    {
        {
            std::lock_guard lock(mImpl->mutex);
            mImpl->cancelRequests.push_back(id);
        }
        curl_multi_wakeup(mImpl->multi);
    }
}
