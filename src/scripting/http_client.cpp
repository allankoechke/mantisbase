#include "../../include/mantisbase/scripting/http_client.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../include/mantisbase/scripting/duk_json.h"
#include "../../include/mantisbase/scripting/script_lock.h"

#include <drogon/HttpClient.h>
#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <drogon/WebSocketClient.h>
#include <trantor/net/EventLoopThread.h>
#include <trantor/net/InetAddress.h>
#include <trantor/net/TcpClient.h>
#include <trantor/net/TLSPolicy.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <mutex>
#include <optional>
#include <sstream>
#include <utility>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#endif

namespace mb {
    namespace {
        using json = nlohmann::json;
        constexpr std::size_t kScriptBodyLimit = 8 * 1024 * 1024;
        constexpr std::size_t kFileBodyLimit = 32 * 1024 * 1024;

        std::string lower(std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return value;
        }

        std::string upper(std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return value;
        }

        std::string trimCopy(const std::string &value) {
            std::size_t begin = 0;
            while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin])))
                ++begin;
            std::size_t end = value.size();
            while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])))
                --end;
            return value.substr(begin, end - begin);
        }

        std::string urlEncode(const std::string &value) {
            static constexpr char hex[] = "0123456789ABCDEF";
            std::string out;
            out.reserve(value.size());
            for (const unsigned char c: value) {
                if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
                    out.push_back(static_cast<char>(c));
                else {
                    out.push_back('%');
                    out.push_back(hex[c >> 4]);
                    out.push_back(hex[c & 0x0f]);
                }
            }
            return out;
        }

        std::string urlDecode(const std::string &value) {
            std::string out;
            out.reserve(value.size());
            for (std::size_t i = 0; i < value.size(); ++i) {
                if (value[i] == '%' && i + 2 < value.size()) {
                    int decoded = 0;
                    const auto parsed = std::from_chars(value.data() + i + 1, value.data() + i + 3, decoded, 16);
                    if (parsed.ec == std::errc{} && parsed.ptr == value.data() + i + 3) {
                        out.push_back(static_cast<char>(decoded));
                        i += 2;
                        continue;
                    }
                }
                out.push_back(value[i] == '+' ? ' ' : value[i]);
            }
            return out;
        }

        std::string base64Encode(const std::string &value) {
            static constexpr char table[] =
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out;
            out.reserve(((value.size() + 2) / 3) * 4);
            unsigned int bits = 0;
            int count = 0;
            for (const unsigned char c: value) {
                bits = (bits << 8) | c;
                count += 8;
                while (count >= 6) {
                    count -= 6;
                    out.push_back(table[(bits >> count) & 0x3f]);
                }
            }
            if (count > 0)
                out.push_back(table[(bits << (6 - count)) & 0x3f]);
            while (out.size() % 4 != 0)
                out.push_back('=');
            return out;
        }

        bool isUtf8(const std::string &value) {
            const auto *bytes = reinterpret_cast<const unsigned char *>(value.data());
            for (std::size_t i = 0; i < value.size();) {
                if (bytes[i] <= 0x7f) {
                    ++i;
                    continue;
                }
                int extra = 0;
                if ((bytes[i] & 0xe0) == 0xc0) extra = 1;
                else if ((bytes[i] & 0xf0) == 0xe0) extra = 2;
                else if ((bytes[i] & 0xf8) == 0xf0) extra = 3;
                else return false;
                if (i + static_cast<std::size_t>(extra) >= value.size())
                    return false;
                for (int j = 1; j <= extra; ++j) {
                    if ((bytes[i + j] & 0xc0) != 0x80)
                        return false;
                }
                i += static_cast<std::size_t>(extra) + 1;
            }
            return true;
        }

        void pushJson(duk_context *ctx, const json &value) {
            dukglue::types::DukType<json>::push<json>(ctx, value);
        }

        struct ParsedUrl {
            std::string scheme;
            std::string host;
            int port = 0;
            std::string path = "/";
            std::string query;
            bool secure = false;
        };

        std::optional<ParsedUrl> parseUrl(const std::string &input, const bool websocket) {
            const auto scheme_end = input.find("://");
            if (scheme_end == std::string::npos || scheme_end == 0)
                return std::nullopt;
            ParsedUrl url;
            url.scheme = lower(input.substr(0, scheme_end));
            if (websocket) {
                if (url.scheme == "http") url.scheme = "ws";
                else if (url.scheme == "https") url.scheme = "wss";
                if (url.scheme != "ws" && url.scheme != "wss")
                    return std::nullopt;
            } else if (url.scheme == "ws") {
                url.scheme = "http";
            } else if (url.scheme == "wss") {
                url.scheme = "https";
            }
            if (url.scheme != "http" && url.scheme != "https" && url.scheme != "ws" && url.scheme != "wss")
                return std::nullopt;
            url.secure = url.scheme == "https" || url.scheme == "wss";

            std::string rest = input.substr(scheme_end + 3);
            const auto hash = rest.find('#');
            if (hash != std::string::npos)
                rest.resize(hash);
            if (rest.empty())
                return std::nullopt;

            std::size_t slash = std::string::npos;
            if (rest.front() == '[') {
                const auto bracket = rest.find(']');
                if (bracket == std::string::npos)
                    return std::nullopt;
                slash = rest.find('/', bracket);
            } else {
                slash = rest.find('/');
            }
            const auto authority = slash == std::string::npos ? rest : rest.substr(0, slash);
            auto path = slash == std::string::npos ? std::string{"/"} : rest.substr(slash);
            if (authority.empty())
                return std::nullopt;
            const auto query_at = path.find('?');
            if (query_at == std::string::npos) {
                url.path = path.empty() ? "/" : path;
            } else {
                url.path = path.substr(0, query_at);
                url.query = path.substr(query_at + 1);
                if (url.path.empty())
                    url.path = "/";
            }

            try {
                if (authority.front() == '[') {
                    const auto bracket = authority.find(']');
                    url.host = authority.substr(1, bracket - 1);
                    if (bracket + 1 < authority.size() && authority[bracket + 1] == ':')
                        url.port = std::stoi(authority.substr(bracket + 2));
                } else {
                    const auto colon = authority.rfind(':');
                    if (colon != std::string::npos && authority.find(':') == colon) {
                        url.host = authority.substr(0, colon);
                        url.port = std::stoi(authority.substr(colon + 1));
                    } else {
                        url.host = authority;
                    }
                }
            } catch (const std::exception &) {
                return std::nullopt;
            }
            if (url.host.empty())
                return std::nullopt;
            if (url.port == 0)
                url.port = url.secure ? 443 : 80;
            if (url.port < 1 || url.port > 65535)
                return std::nullopt;
            return url;
        }

        std::string hostLiteral(const ParsedUrl &url) {
            if (url.host.find(':') != std::string::npos)
                return "[" + url.host + "]";
            return url.host;
        }

        std::string urlString(const ParsedUrl &url) {
            std::string out = url.scheme + "://" + hostLiteral(url);
            const bool default_port = (url.secure && url.port == 443) || (!url.secure && url.port == 80);
            if (!default_port)
                out += ":" + std::to_string(url.port);
            out += url.path.empty() ? "/" : url.path;
            if (!url.query.empty())
                out += "?" + url.query;
            return out;
        }

        std::string originString(const ParsedUrl &url) {
            return url.scheme + "://" + hostLiteral(url) + ":" + std::to_string(url.port);
        }

        std::optional<ParsedUrl> resolveRedirect(const ParsedUrl &base, const std::string &location) {
            const auto trimmed = trimCopy(location);
            if (trimmed.empty())
                return std::nullopt;
            if (trimmed.find("://") != std::string::npos)
                return parseUrl(trimmed, false);
            if (trimmed.starts_with("//"))
                return parseUrl(base.scheme + ":" + trimmed, false);

            ParsedUrl next = base;
            next.query.clear();
            std::string path = trimmed;
            if (!path.starts_with('/')) {
                const auto slash = base.path.rfind('/');
                const auto dir = slash == std::string::npos ? std::string{"/"} : base.path.substr(0, slash + 1);
                path = dir + path;
            }
            const auto query_at = path.find('?');
            if (query_at == std::string::npos) {
                next.path = path.empty() ? "/" : path;
            } else {
                next.path = path.substr(0, query_at);
                next.query = path.substr(query_at + 1);
                if (next.path.empty())
                    next.path = "/";
            }
            return next;
        }

        bool resolveAddress(const ParsedUrl &url, trantor::InetAddress &address, std::string &error) {
            in_addr ipv4{};
            in6_addr ipv6{};
            if (::inet_pton(AF_INET, url.host.c_str(), &ipv4) == 1) {
                address = trantor::InetAddress(url.host, static_cast<uint16_t>(url.port), false);
                return !address.isUnspecified();
            }
            if (::inet_pton(AF_INET6, url.host.c_str(), &ipv6) == 1) {
                address = trantor::InetAddress(url.host, static_cast<uint16_t>(url.port), true);
                return !address.isUnspecified();
            }

            addrinfo hints{};
            hints.ai_socktype = SOCK_STREAM;
            hints.ai_family = AF_UNSPEC;
            addrinfo *result = nullptr;
            const auto port = std::to_string(url.port);
            const auto rc = ::getaddrinfo(url.host.c_str(), port.c_str(), &hints, &result);
            if (rc != 0 || result == nullptr) {
                error = rc != 0 ? ::gai_strerror(rc) : "DNS lookup failed";
                return false;
            }
            bool found = false;
            for (auto *info = result; info != nullptr; info = info->ai_next) {
                if (info->ai_family == AF_INET && info->ai_addr != nullptr) {
                    address = trantor::InetAddress(*reinterpret_cast<sockaddr_in *>(info->ai_addr));
                    found = true;
                    break;
                }
                if (info->ai_family == AF_INET6 && info->ai_addr != nullptr) {
                    address = trantor::InetAddress(*reinterpret_cast<sockaddr_in6 *>(info->ai_addr));
                    found = true;
                    break;
                }
            }
            ::freeaddrinfo(result);
            if (!found)
                error = "DNS lookup failed";
            return found;
        }

        struct HttpResult {
            int status = 0;
            std::string statusText;
            std::string url;
            json headers = json::object();
            std::string body;
            std::string error;
        };

        std::string statusTextFor(const int status) {
            switch (status) {
                case 200: return "OK";
                case 201: return "Created";
                case 204: return "No Content";
                case 301: return "Moved Permanently";
                case 302: return "Found";
                case 304: return "Not Modified";
                case 307: return "Temporary Redirect";
                case 308: return "Permanent Redirect";
                case 400: return "Bad Request";
                case 401: return "Unauthorized";
                case 403: return "Forbidden";
                case 404: return "Not Found";
                case 500: return "Internal Server Error";
                case 503: return "Service Unavailable";
                default: return {};
            }
        }

        bool isRedirect(const int status) {
            return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
        }

        std::optional<drogon::HttpMethod> httpMethod(const std::string &name) {
            const auto method = upper(name);
            if (method == "GET") return drogon::Get;
            if (method == "POST") return drogon::Post;
            if (method == "PUT") return drogon::Put;
            if (method == "PATCH") return drogon::Patch;
            if (method == "DELETE") return drogon::Delete;
            if (method == "HEAD") return drogon::Head;
            if (method == "OPTIONS") return drogon::Options;
            return std::nullopt;
        }

        int readTimeout(const json &options, const int fallback) {
            if (!options.contains("timeout") || !options["timeout"].is_number())
                return fallback;
            const auto ms = options["timeout"].get<double>();
            if (ms < 0)
                return 0;
            if (ms > 600000)
                return 600000;
            return static_cast<int>(ms);
        }

        bool insecureTls(const json &options) {
            return options.contains("insecure") && options["insecure"].is_boolean() && options["insecure"].get<bool>();
        }

        std::string jsonText(const json &value) {
            if (value.is_string())
                return value.get<std::string>();
            if (value.is_boolean())
                return value.get<bool>() ? "true" : "false";
            if (value.is_number_integer())
                return std::to_string(value.get<long long>());
            if (value.is_number_unsigned())
                return std::to_string(value.get<unsigned long long>());
            if (value.is_number_float())
                return std::to_string(value.get<double>());
            return value.dump();
        }

        void addQuery(drogon::HttpRequestPtr &req, const std::string &query) {
            std::size_t cursor = 0;
            while (cursor < query.size()) {
                auto amp = query.find('&', cursor);
                if (amp == std::string::npos)
                    amp = query.size();
                const auto part = query.substr(cursor, amp - cursor);
                cursor = amp + 1;
                if (part.empty())
                    continue;
                const auto eq = part.find('=');
                const auto key = urlDecode(eq == std::string::npos ? part : part.substr(0, eq));
                const auto value = urlDecode(eq == std::string::npos ? std::string{} : part.substr(eq + 1));
                req->setQueryParameter(key, value);
            }
        }

        void addOptionQuery(drogon::HttpRequestPtr &req, const json &options) {
            if (!options.contains("query") || !options["query"].is_object())
                return;
            for (const auto &[key, value]: options["query"].items())
                req->setQueryParameter(key, jsonText(value));
        }

        void addHeaders(drogon::HttpRequestPtr &req, const json &options) {
            if (!options.contains("headers") || !options["headers"].is_object())
                return;
            for (const auto &[key, value]: options["headers"].items()) {
                if (value.is_string())
                    req->addHeader(key, value.get<std::string>());
            }
        }

        bool hasHeader(const json &options, const std::string &name) {
            if (!options.contains("headers") || !options["headers"].is_object())
                return false;
            const auto expected = lower(name);
            for (const auto &[key, _]: options["headers"].items()) {
                if (lower(key) == expected)
                    return true;
            }
            return false;
        }

        std::string headerValue(const json &headers, const std::string &name) {
            const auto key = lower(name);
            if (headers.contains(key) && headers[key].is_string())
                return headers[key].get<std::string>();
            return {};
        }

        struct PreparedBody {
            std::string data;
            std::string contentType;
            bool set = false;
            std::string error;
        };

        PreparedBody prepareBody(const json &options) {
            PreparedBody body;
            if (options.contains("json")) {
                body.data = options["json"].dump();
                body.contentType = "application/json";
                body.set = true;
                return body;
            }
            if (options.contains("form") && options["form"].is_object()) {
                std::string encoded;
                for (const auto &[key, value]: options["form"].items()) {
                    if (!encoded.empty())
                        encoded.push_back('&');
                    encoded += urlEncode(key);
                    encoded.push_back('=');
                    encoded += urlEncode(jsonText(value));
                }
                body.data = std::move(encoded);
                body.contentType = "application/x-www-form-urlencoded";
                body.set = true;
                return body;
            }
            if (options.contains("body") && options["body"].is_string()) {
                body.data = options["body"].get<std::string>();
                body.set = true;
            }
            return body;
        }

        json responseJson(const HttpResult &result, const bool include_body) {
            json out = {
                {"ok", result.error.empty() && result.status >= 200 && result.status < 300},
                {"status", result.status},
                {"statusText", result.statusText},
                {"url", result.url},
                {"headers", result.headers},
                {"bytes", result.body.size()},
                {"error", result.error}
            };
            if (!include_body)
                return out;
            if (isUtf8(result.body))
                out["body"] = result.body;
            else {
                out["body"] = base64Encode(result.body);
                out["encoding"] = "base64";
            }
            return out;
        }

        struct ClientRelease {
            trantor::EventLoop *loop = nullptr;
            drogon::HttpClientPtr client;

            ~ClientRelease() {
                if (!client)
                    return;
                if (loop != nullptr && !loop->isInLoopThread()) {
                    std::promise<void> done;
                    auto wait = done.get_future();
                    auto held = std::move(client);
                    loop->runInLoop([held = std::move(held), &done]() mutable {
                        held.reset();
                        done.set_value();
                    });
                    wait.wait();
                    return;
                }
                client.reset();
            }
        };

        HttpResult executeOnce(trantor::EventLoop *loop, const ParsedUrl &url, const std::string &method,
                               const json &options, const PreparedBody *replacement, const std::size_t body_limit) {
            HttpResult result;
            result.url = urlString(url);
            if (loop == nullptr) {
                result.error = "HTTP client loop is not running";
                return result;
            }
            const auto verb = httpMethod(method);
            if (!verb) {
                result.error = "Unsupported method `" + method + "`";
                return result;
            }

            auto request = drogon::HttpRequest::newHttpRequest();
            request->setMethod(*verb);
            request->setPath(url.path.empty() ? "/" : url.path);
            request->setPathEncode(false);
            addQuery(request, url.query);
            addOptionQuery(request, options);
            addHeaders(request, options);

            PreparedBody owned;
            const PreparedBody *body = replacement;
            if (body == nullptr) {
                owned = prepareBody(options);
                body = &owned;
            }
            if (!body->error.empty()) {
                result.error = body->error;
                return result;
            }
            if (body->set) {
                request->setBody(body->data);
                if (!body->contentType.empty() && !hasHeader(options, "content-type"))
                    request->addHeader("Content-Type", body->contentType);
            }

            const double timeout = static_cast<double>(readTimeout(options, 30000)) / 1000.0;
            ClientRelease release;
            release.loop = loop;
            release.client = drogon::HttpClient::newHttpClient(originString(url), loop, false, !insecureTls(options));
            release.client->setUserAgent("MantisBase");
            const auto [code, response] = release.client->sendRequest(request, timeout);
            if (code != drogon::ReqResult::Ok || response == nullptr) {
                result.error = std::string(drogon::to_string_view(code));
                return result;
            }

            result.status = static_cast<int>(response->statusCode());
            result.statusText = statusTextFor(result.status);
            for (const auto &[key, value]: response->headers())
                result.headers[lower(key)] = value;
            const auto view = response->getBody();
            if (view.size() > body_limit) {
                result.error = "Response body exceeds the script client limit";
                result.body.clear();
                return result;
            }
            result.body.assign(view.data(), view.size());
            return result;
        }

        HttpResult perform(trantor::EventLoop *loop, ParsedUrl url, std::string method, json options,
                           const PreparedBody *replacement, const std::size_t body_limit) {
            const MbScriptUnlock unlock;
            int redirects = 5;
            if (options.contains("redirects") && options["redirects"].is_number_integer())
                redirects = std::clamp(options["redirects"].get<int>(), 0, 10);

            HttpResult result;
            for (int hop = 0;; ++hop) {
                result = executeOnce(loop, url, method, options, replacement, body_limit);
                if (!result.error.empty() || !isRedirect(result.status) || hop >= redirects)
                    return result;
                const auto location = headerValue(result.headers, "location");
                if (location.empty())
                    return result;
                auto next = resolveRedirect(url, location);
                if (!next) {
                    result.error = "Invalid redirect location";
                    return result;
                }
                const bool become_get = result.status == 303 ||
                                        ((result.status == 301 || result.status == 302) && method != "GET" &&
                                         method != "HEAD");
                if (become_get) {
                    method = "GET";
                    options.erase("json");
                    options.erase("form");
                    options.erase("body");
                    replacement = nullptr;
                }
                url = *next;
            }
        }

        struct OptionRead {
            json value = json::object();
            std::string error;
        };

        OptionRead readOptions(duk_context *ctx, const duk_idx_t index) {
            OptionRead options;
            if (duk_get_top(ctx) <= index || duk_is_null_or_undefined(ctx, index))
                return options;
            if (!duk_is_object(ctx, index) || duk_is_array(ctx, index)) {
                options.error = "Options must be an object";
                return options;
            }
            options.value = dukglue::types::DukType<json>::read<json>(ctx, index);
            if (!options.value.is_object())
                options.error = "Options must be an object";
            return options;
        }

        duk_ret_t fail(duk_context *ctx, const std::string &url, const std::string &error) {
            pushJson(ctx, responseJson(HttpResult{.url = url, .error = error}, false));
            return 1;
        }

        duk_ret_t callHttp(duk_context *ctx, trantor::EventLoop *loop, const std::string &method_override) {
            if (duk_get_top(ctx) < 1 || !duk_is_string(ctx, 0))
                duk_error(ctx, DUK_ERR_TYPE_ERROR, "Expected a URL string");
            const std::string url = duk_get_string(ctx, 0);
            const auto options = readOptions(ctx, 1);
            if (!options.error.empty())
                return fail(ctx, url, options.error);
            const auto parsed = parseUrl(url, false);
            if (!parsed)
                return fail(ctx, url, "Invalid URL");
            std::string method = method_override;
            if (method.empty()) {
                method = "GET";
                if (options.value.contains("method") && options.value["method"].is_string())
                    method = options.value["method"].get<std::string>();
            }
            try {
                const auto result = perform(loop, *parsed, method, options.value, nullptr, kScriptBodyLimit);
                pushJson(ctx, responseJson(result, true));
            } catch (const std::exception &ex) {
                return fail(ctx, url, ex.what());
            }
            return 1;
        }

        std::string readFile(const std::string &path, std::string &error) {
            std::ifstream input(path, std::ios::binary);
            if (!input) {
                error = "File not found";
                return {};
            }
            std::string data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            if (!input.good() && !input.eof()) {
                error = "Could not read file";
                return {};
            }
            return data;
        }

        std::string safeFileName(const std::string &path) {
            const auto slash = path.find_last_of("/\\");
            auto name = slash == std::string::npos ? path : path.substr(slash + 1);
            name.erase(std::remove_if(name.begin(), name.end(), [](const char c) {
                return c == '"' || c == '\r' || c == '\n';
            }), name.end());
            return name.empty() ? "file" : name;
        }

        std::string messageTypeName(const drogon::WebSocketMessageType type) {
            switch (type) {
                case drogon::WebSocketMessageType::Text: return "text";
                case drogon::WebSocketMessageType::Binary: return "binary";
                case drogon::WebSocketMessageType::Ping: return "ping";
                case drogon::WebSocketMessageType::Pong: return "pong";
                case drogon::WebSocketMessageType::Close: return "close";
                default: return "unknown";
            }
        }
    }

    struct MbScriptWebSocket::Impl {
        trantor::EventLoop *loop = nullptr;
        drogon::WebSocketClientPtr client;
        mutable std::mutex mutex;
        std::condition_variable cv;
        std::deque<json> messages;
        bool connected = false;
        bool closed = false;
        bool ready = false;
        std::string error;

        json receive(const int timeout_ms) {
            std::unique_lock lock(mutex);
            if (messages.empty()) {
                cv.wait_for(lock, std::chrono::milliseconds(std::max(timeout_ms, 0)), [&] {
                    return !messages.empty() || closed || !error.empty();
                });
            }
            if (!messages.empty()) {
                auto message = std::move(messages.front());
                messages.pop_front();
                return message;
            }
            return nullptr;
        }

        void push(std::string data, const drogon::WebSocketMessageType type) {
            json message = {{"type", messageTypeName(type)}};
            if (type == drogon::WebSocketMessageType::Text && isUtf8(data))
                message["data"] = std::move(data);
            else {
                message["data"] = base64Encode(data);
                if (type != drogon::WebSocketMessageType::Text)
                    message["encoding"] = "base64";
                else {
                    message["type"] = "binary";
                    message["encoding"] = "base64";
                }
            }
            std::lock_guard lock(mutex);
            if (closed)
                return;
            if (messages.size() >= 256)
                messages.pop_front();
            messages.push_back(std::move(message));
            cv.notify_all();
        }
    };

    MbScriptWebSocket::MbScriptWebSocket() : impl_(std::make_unique<Impl>()) {}

    MbScriptWebSocket::~MbScriptWebSocket() {
        close();
    }

    std::shared_ptr<MbScriptWebSocket> MbScriptWebSocket::open(trantor::EventLoopThread &loop_thread,
                                                              const std::string &url,
                                                              const json &options) {
        auto socket = std::shared_ptr<MbScriptWebSocket>(new MbScriptWebSocket());
        auto *loop = loop_thread.getLoop();
        socket->impl_->loop = loop;
        const auto parsed = parseUrl(url, true);
        if (!parsed || loop == nullptr) {
            socket->impl_->error = loop == nullptr ? "HTTP client loop is not running" : "Invalid URL";
            socket->impl_->ready = true;
            return socket;
        }

        std::weak_ptr<MbScriptWebSocket> weak = socket;
        socket->impl_->client = drogon::WebSocketClient::newWebSocketClient(
            originString(*parsed), loop, false, !insecureTls(options));
        socket->impl_->client->setMessageHandler(
            [weak](std::string &&message, const drogon::WebSocketClientPtr &,
                   const drogon::WebSocketMessageType &type) {
                if (const auto self = weak.lock())
                    self->impl_->push(std::move(message), type);
            });
        socket->impl_->client->setConnectionClosedHandler([weak](const drogon::WebSocketClientPtr &) {
            const auto self = weak.lock();
            if (!self)
                return;
            std::lock_guard lock(self->impl_->mutex);
            self->impl_->connected = false;
            self->impl_->closed = true;
            self->impl_->cv.notify_all();
        });

        auto request = drogon::HttpRequest::newHttpRequest();
        request->setPath(parsed->path.empty() ? "/" : parsed->path);
        request->setPathEncode(false);
        addQuery(request, parsed->query);
        addOptionQuery(request, options);
        addHeaders(request, options);

        socket->impl_->client->connectToServer(
            request,
            [weak](const drogon::ReqResult result, const drogon::HttpResponsePtr &,
                   const drogon::WebSocketClientPtr &) {
                const auto self = weak.lock();
                if (!self)
                    return;
                std::lock_guard lock(self->impl_->mutex);
                if (result == drogon::ReqResult::Ok)
                    self->impl_->connected = true;
                else
                    self->impl_->error = std::string(drogon::to_string_view(result));
                self->impl_->ready = true;
                self->impl_->cv.notify_all();
            });

        std::unique_lock lock(socket->impl_->mutex);
        socket->impl_->cv.wait_for(lock, std::chrono::milliseconds(readTimeout(options, 10000)), [&] {
            return socket->impl_->ready;
        });
        if (!socket->impl_->ready)
            socket->impl_->error = "Timeout";
        const bool timed_out = !socket->impl_->ready;
        lock.unlock();
        if (timed_out)
            socket->close();
        return socket;
    }

    bool MbScriptWebSocket::connected() const {
        std::lock_guard lock(impl_->mutex);
        return impl_->connected && !impl_->closed;
    }

    std::string MbScriptWebSocket::error() const {
        std::lock_guard lock(impl_->mutex);
        return impl_->error;
    }

    bool MbScriptWebSocket::send(const std::string &data) {
        drogon::WebSocketClientPtr client;
        trantor::EventLoop *loop = nullptr;
        {
            std::lock_guard lock(impl_->mutex);
            if (!impl_->connected || impl_->closed || !impl_->client)
                return false;
            client = impl_->client;
            loop = impl_->loop;
        }
        if (loop == nullptr)
            return false;
        std::promise<bool> done;
        auto wait = done.get_future();
        loop->runInLoop([client, data, &done] {
            const auto connection = client->getConnection();
            if (!connection || !connection->connected()) {
                done.set_value(false);
                return;
            }
            connection->send(data);
            done.set_value(true);
        });
        return wait.get();
    }

    bool MbScriptWebSocket::sendJson(const MbScriptJson &body) {
        return send(body.value.dump());
    }

    duk_ret_t MbScriptWebSocket::receive(duk_context *ctx) {
        int timeout = 30000;
        if (duk_get_top(ctx) >= 1 && !duk_is_null_or_undefined(ctx, 0)) {
            if (!duk_is_number(ctx, 0))
                duk_error(ctx, DUK_ERR_TYPE_ERROR, "Timeout must be a number of milliseconds");
            timeout = static_cast<int>(duk_get_number(ctx, 0));
        }
        const auto message = withoutScriptLock([&] { return impl_->receive(timeout); });
        if (message.is_null())
            duk_push_null(ctx);
        else
            pushJson(ctx, message);
        return 1;
    }

    void MbScriptWebSocket::close() {
        drogon::WebSocketClientPtr client;
        trantor::EventLoop *loop = nullptr;
        {
            std::lock_guard lock(impl_->mutex);
            impl_->closed = true;
            impl_->connected = false;
            client = std::move(impl_->client);
            loop = impl_->loop;
            impl_->cv.notify_all();
        }
        if (!client || loop == nullptr)
            return;
        if (loop->isInLoopThread()) {
            client->stop();
            client.reset();
            return;
        }
        std::promise<void> done;
        auto wait = done.get_future();
        loop->runInLoop([client = std::move(client), &done]() mutable {
            client->stop();
            client.reset();
            done.set_value();
        });
        wait.wait();
    }

    struct MbScriptEventSource::Impl {
        trantor::EventLoop *loop = nullptr;
        std::shared_ptr<trantor::TcpClient> tcp;
        mutable std::mutex mutex;
        std::condition_variable cv;
        std::deque<json> events;
        std::string inbound;
        std::string stream;
        std::string sse;
        std::string request;
        std::string error;
        std::size_t parsed = 0;
        std::size_t chunk_left = 0;
        long long content_length = -1;
        bool headers_done = false;
        bool chunked = false;
        bool in_chunk = false;
        bool failed = false;
        bool closed = false;

        void fail(const std::string &message) {
            if (error.empty())
                error = message;
            failed = true;
        }

        void appendEvent(const std::string &block) {
            std::string event = "message";
            std::string data;
            std::string id;
            bool any = false;
            std::size_t cursor = 0;
            while (cursor < block.size()) {
                auto end = block.find('\n', cursor);
                if (end == std::string::npos)
                    end = block.size();
                auto line = block.substr(cursor, end - cursor);
                cursor = end + 1;
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty() || line.front() == ':')
                    continue;
                any = true;
                const auto colon = line.find(':');
                const auto field = colon == std::string::npos ? line : line.substr(0, colon);
                auto value = colon == std::string::npos ? std::string{} : line.substr(colon + 1);
                if (!value.empty() && value.front() == ' ')
                    value.erase(value.begin());
                if (field == "event") event = value;
                else if (field == "data") {
                    if (!data.empty())
                        data.push_back('\n');
                    data += value;
                } else if (field == "id") {
                    id = value;
                }
            }
            if (!any)
                return;
            if (events.size() >= 256)
                events.pop_front();
            events.push_back({{"event", event}, {"data", data}, {"id", id}});
        }

        void extractEvents() {
            while (true) {
                const auto pos = sse.find("\n\n", parsed);
                if (pos == std::string::npos)
                    break;
                appendEvent(sse.substr(parsed, pos - parsed));
                parsed = pos + 2;
            }
            if (parsed > 4096) {
                sse.erase(0, parsed);
                parsed = 0;
            }
        }

        void consumeBody() {
            if (chunked) {
                while (!failed) {
                    if (!in_chunk) {
                        const auto pos = stream.find("\r\n");
                        if (pos == std::string::npos)
                            return;
                        auto line = trimCopy(stream.substr(0, pos));
                        const auto semi = line.find(';');
                        if (semi != std::string::npos)
                            line.resize(semi);
                        line = trimCopy(line);
                        if (line.empty()) {
                            fail("Bad chunked response");
                            return;
                        }
                        std::size_t size = 0;
                        const auto parsed_size = std::from_chars(line.data(), line.data() + line.size(), size, 16);
                        if (parsed_size.ec != std::errc{}) {
                            fail("Bad chunked response");
                            return;
                        }
                        stream.erase(0, pos + 2);
                        if (size == 0) {
                            closed = true;
                            return;
                        }
                        chunk_left = size;
                        in_chunk = true;
                    }
                    if (stream.size() < chunk_left + 2)
                        return;
                    sse.append(stream, 0, chunk_left);
                    stream.erase(0, chunk_left + 2);
                    in_chunk = false;
                    chunk_left = 0;
                    extractEvents();
                }
                return;
            }

            if (content_length >= 0) {
                if (stream.size() < static_cast<std::size_t>(content_length))
                    return;
                sse.append(stream, 0, static_cast<std::size_t>(content_length));
                stream.erase(0, static_cast<std::size_t>(content_length));
                extractEvents();
                closed = true;
                return;
            }
            sse.append(stream);
            stream.clear();
            extractEvents();
        }

        bool parseHeaders() {
            auto end = inbound.find("\r\n\r\n");
            std::size_t separator = 4;
            if (end == std::string::npos) {
                end = inbound.find("\n\n");
                separator = 2;
            }
            if (end == std::string::npos) {
                if (inbound.size() > 64 * 1024)
                    fail("Response headers are too large");
                return false;
            }
            const auto block = inbound.substr(0, end);
            stream.append(inbound, end + separator, std::string::npos);
            inbound.clear();
            headers_done = true;

            std::size_t line_end = block.find('\n');
            auto status_line = line_end == std::string::npos ? block : block.substr(0, line_end);
            if (!status_line.empty() && status_line.back() == '\r')
                status_line.pop_back();
            const auto first = status_line.find(' ');
            const auto second = first == std::string::npos ? std::string::npos : status_line.find(' ', first + 1);
            int status = 0;
            if (first != std::string::npos) {
                try {
                    status = std::stoi(status_line.substr(first + 1, second == std::string::npos
                                                                              ? std::string::npos
                                                                              : second - first - 1));
                } catch (const std::exception &) {
                    status = 0;
                }
            }
            if (status < 200 || status >= 300)
                fail(status == 0 ? "Bad response" : "HTTP " + std::to_string(status));

            std::size_t cursor = line_end == std::string::npos ? block.size() : line_end + 1;
            while (cursor < block.size()) {
                auto next = block.find('\n', cursor);
                if (next == std::string::npos)
                    next = block.size();
                auto line = block.substr(cursor, next - cursor);
                cursor = next + 1;
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                const auto colon = line.find(':');
                if (colon == std::string::npos)
                    continue;
                const auto name = lower(trimCopy(line.substr(0, colon)));
                const auto value = trimCopy(line.substr(colon + 1));
                if (name == "transfer-encoding" && lower(value).find("chunked") != std::string::npos)
                    chunked = true;
                else if (name == "content-length") {
                    try {
                        content_length = std::stoll(value);
                    } catch (const std::exception &) {
                        fail("Bad content length");
                    }
                }
            }
            return true;
        }

        void onBytes(std::string bytes) {
            std::lock_guard lock(mutex);
            if (closed || failed)
                return;
            if (!headers_done) {
                inbound += bytes;
                if (!parseHeaders() && !failed)
                    return;
            } else {
                stream += bytes;
            }
            if (sse.size() + stream.size() > kFileBodyLimit) {
                fail("Event stream exceeded the script client limit");
                return;
            }
            consumeBody();
            cv.notify_all();
        }

        json next(const int timeout_ms) {
            std::unique_lock lock(mutex);
            if (events.empty()) {
                cv.wait_for(lock, std::chrono::milliseconds(std::max(timeout_ms, 0)), [&] {
                    return !events.empty() || failed || closed;
                });
            }
            if (!events.empty()) {
                auto event = std::move(events.front());
                events.pop_front();
                return event;
            }
            if (failed || closed)
                return json{{"closed", true}, {"error", error}};
            return nullptr;
        }
    };

    MbScriptEventSource::MbScriptEventSource() : impl_(std::make_unique<Impl>()) {}

    MbScriptEventSource::~MbScriptEventSource() {
        close();
    }

    std::shared_ptr<MbScriptEventSource> MbScriptEventSource::open(trantor::EventLoopThread &loop_thread,
                                                                  const std::string &url,
                                                                  const json &options) {
        auto source = std::shared_ptr<MbScriptEventSource>(new MbScriptEventSource());
        auto *loop = loop_thread.getLoop();
        source->impl_->loop = loop;
        const auto parsed = parseUrl(url, false);
        if (!parsed || loop == nullptr) {
            source->impl_->error = loop == nullptr ? "HTTP client loop is not running" : "Invalid URL";
            source->impl_->failed = true;
            return source;
        }
        if (parsed->scheme != "http" && parsed->scheme != "https") {
            source->impl_->error = "EventSource URL must be http or https";
            source->impl_->failed = true;
            return source;
        }

        trantor::InetAddress address;
        std::string resolve_error;
        if (!resolveAddress(*parsed, address, resolve_error)) {
            source->impl_->error = resolve_error.empty() ? "DNS lookup failed" : resolve_error;
            source->impl_->failed = true;
            return source;
        }

        std::string target = parsed->path.empty() ? "/" : parsed->path;
        if (!parsed->query.empty())
            target += "?" + parsed->query;
        if (options.contains("query") && options["query"].is_object()) {
            std::string extra;
            for (const auto &[key, value]: options["query"].items()) {
                if (!extra.empty())
                    extra.push_back('&');
                extra += urlEncode(key);
                extra.push_back('=');
                extra += urlEncode(jsonText(value));
            }
            if (!extra.empty()) {
                target += target.find('?') == std::string::npos ? '?' : '&';
                target += extra;
            }
        }

        std::ostringstream request;
        request << "GET " << target << " HTTP/1.1\r\n";
        request << "Host: " << hostLiteral(*parsed) << ":" << parsed->port << "\r\n";
        request << "User-Agent: MantisBase\r\n";
        request << "Accept: text/event-stream\r\n";
        request << "Cache-Control: no-cache\r\n";
        request << "Connection: keep-alive\r\n";
        if (options.contains("headers") && options["headers"].is_object()) {
            for (const auto &[key, value]: options["headers"].items()) {
                if (!value.is_string())
                    continue;
                const auto name = lower(key);
                if (name == "host" || name == "content-length" || name == "transfer-encoding")
                    continue;
                request << key << ": " << value.get<std::string>() << "\r\n";
            }
        }
        request << "\r\n";
        source->impl_->request = request.str();

        std::weak_ptr<MbScriptEventSource> weak = source;
        std::promise<void> started;
        auto started_wait = started.get_future();
        loop->runInLoop([source, weak, address, secure = parsed->secure, host = parsed->host,
                         insecure = insecureTls(options), &started] {
            auto tcp = std::make_shared<trantor::TcpClient>(source->impl_->loop, address, "mb-sse");
            if (secure) {
                auto policy = trantor::TLSPolicy::defaultClientPolicy();
                policy->setValidate(!insecure).setHostname(host);
                tcp->enableSSL(std::move(policy));
            }
            tcp->setConnectionCallback([weak](const trantor::TcpConnectionPtr &connection) {
                const auto self = weak.lock();
                if (!self)
                    return;
                if (connection->connected()) {
                    std::string request;
                    {
                        std::lock_guard lock(self->impl_->mutex);
                        request = self->impl_->request;
                    }
                    connection->send(request);
                    return;
                }
                std::lock_guard lock(self->impl_->mutex);
                self->impl_->closed = true;
                self->impl_->cv.notify_all();
            });
            tcp->setConnectionErrorCallback([weak] {
                const auto self = weak.lock();
                if (!self)
                    return;
                std::lock_guard lock(self->impl_->mutex);
                self->impl_->fail("Network failure");
                self->impl_->cv.notify_all();
            });
            tcp->setSSLErrorCallback([weak](trantor::SSLError) {
                const auto self = weak.lock();
                if (!self)
                    return;
                std::lock_guard lock(self->impl_->mutex);
                self->impl_->fail("TLS handshake failed");
                self->impl_->cv.notify_all();
            });
            tcp->setMessageCallback([weak](const trantor::TcpConnectionPtr &, trantor::MsgBuffer *buffer) {
                const auto self = weak.lock();
                if (!self || buffer == nullptr || buffer->readableBytes() == 0)
                    return;
                std::string bytes(buffer->peek(), buffer->readableBytes());
                buffer->retrieve(buffer->readableBytes());
                self->impl_->onBytes(std::move(bytes));
            });
            {
                std::lock_guard lock(source->impl_->mutex);
                source->impl_->tcp = tcp;
            }
            tcp->connect();
            started.set_value();
        });
        started_wait.wait();

        std::unique_lock lock(source->impl_->mutex);
        source->impl_->cv.wait_for(lock, std::chrono::milliseconds(readTimeout(options, 10000)), [&] {
            return source->impl_->headers_done || source->impl_->failed;
        });
        const bool timed_out = !source->impl_->headers_done && !source->impl_->failed;
        if (timed_out)
            source->impl_->fail("Timeout");
        lock.unlock();
        if (timed_out)
            source->close();
        return source;
    }

    std::string MbScriptEventSource::error() const {
        std::lock_guard lock(impl_->mutex);
        return impl_->error;
    }

    duk_ret_t MbScriptEventSource::next(duk_context *ctx) {
        int timeout = 30000;
        if (duk_get_top(ctx) >= 1 && !duk_is_null_or_undefined(ctx, 0)) {
            if (!duk_is_number(ctx, 0))
                duk_error(ctx, DUK_ERR_TYPE_ERROR, "Timeout must be a number of milliseconds");
            timeout = static_cast<int>(duk_get_number(ctx, 0));
        }
        const auto event = withoutScriptLock([&] { return impl_->next(timeout); });
        if (event.is_null())
            duk_push_null(ctx);
        else
            pushJson(ctx, event);
        return 1;
    }

    void MbScriptEventSource::close() {
        std::shared_ptr<trantor::TcpClient> tcp;
        trantor::EventLoop *loop = nullptr;
        {
            std::lock_guard lock(impl_->mutex);
            impl_->closed = true;
            tcp = std::move(impl_->tcp);
            loop = impl_->loop;
            impl_->cv.notify_all();
        }
        if (!tcp || loop == nullptr)
            return;
        if (loop->isInLoopThread()) {
            tcp->disconnect();
            tcp->stop();
            tcp.reset();
            return;
        }
        std::promise<void> done;
        auto wait = done.get_future();
        loop->runInLoop([tcp = std::move(tcp), &done]() mutable {
            tcp->disconnect();
            tcp->stop();
            tcp.reset();
            done.set_value();
        });
        wait.wait();
    }

    MbHttp::MbHttp() : loop_(std::make_unique<trantor::EventLoopThread>("mb-http")) {
        loop_->run();
    }

    MbHttp::~MbHttp() = default;

    duk_ret_t MbHttp::fetch(duk_context *ctx) {
        return callHttp(ctx, loop_->getLoop(), "");
    }

    duk_ret_t MbHttp::get(duk_context *ctx) {
        return callHttp(ctx, loop_->getLoop(), "GET");
    }

    duk_ret_t MbHttp::post(duk_context *ctx) {
        return callHttp(ctx, loop_->getLoop(), "POST");
    }

    duk_ret_t MbHttp::put(duk_context *ctx) {
        return callHttp(ctx, loop_->getLoop(), "PUT");
    }

    duk_ret_t MbHttp::patch(duk_context *ctx) {
        return callHttp(ctx, loop_->getLoop(), "PATCH");
    }

    duk_ret_t MbHttp::httpDelete(duk_context *ctx) {
        return callHttp(ctx, loop_->getLoop(), "DELETE");
    }

    duk_ret_t MbHttp::download(duk_context *ctx) {
        if (duk_get_top(ctx) < 2 || !duk_is_string(ctx, 0) || !duk_is_string(ctx, 1))
            duk_error(ctx, DUK_ERR_TYPE_ERROR, "Expected a URL and a file path");
        const std::string url = duk_get_string(ctx, 0);
        const std::string path = duk_get_string(ctx, 1);
        const auto options = readOptions(ctx, 2);
        if (!options.error.empty())
            return fail(ctx, url, options.error);
        const auto parsed = parseUrl(url, false);
        if (!parsed)
            return fail(ctx, url, "Invalid URL");
        try {
            auto result = perform(loop_->getLoop(), *parsed, "GET", options.value, nullptr, kFileBodyLimit);
            if (result.error.empty()) {
                const auto parent = std::filesystem::path(path).parent_path();
                if (!parent.empty())
                    std::filesystem::create_directories(parent);
                std::ofstream output(path, std::ios::binary | std::ios::trunc);
                output.write(result.body.data(), static_cast<std::streamsize>(result.body.size()));
                if (!output)
                    result.error = "Could not write file";
            }
            auto body = responseJson(result, false);
            body["path"] = path;
            pushJson(ctx, body);
        } catch (const std::exception &ex) {
            return fail(ctx, url, ex.what());
        }
        return 1;
    }

    duk_ret_t MbHttp::upload(duk_context *ctx) {
        if (duk_get_top(ctx) < 2 || !duk_is_string(ctx, 0) || !duk_is_string(ctx, 1))
            duk_error(ctx, DUK_ERR_TYPE_ERROR, "Expected a URL and a file path");
        const std::string url = duk_get_string(ctx, 0);
        const std::string path = duk_get_string(ctx, 1);
        const auto options = readOptions(ctx, 2);
        if (!options.error.empty())
            return fail(ctx, url, options.error);
        const auto parsed = parseUrl(url, false);
        if (!parsed)
            return fail(ctx, url, "Invalid URL");

        std::string read_error;
        const auto bytes = readFile(path, read_error);
        if (!read_error.empty())
            return fail(ctx, url, read_error);

        std::string field = "file";
        if (options.value.contains("field") && options.value["field"].is_string() &&
            !options.value["field"].get<std::string>().empty())
            field = options.value["field"].get<std::string>();
        std::string filename = safeFileName(path);
        if (options.value.contains("filename") && options.value["filename"].is_string() &&
            !options.value["filename"].get<std::string>().empty())
            filename = safeFileName(options.value["filename"].get<std::string>());
        std::string content_type = "application/octet-stream";
        if (options.value.contains("contentType") && options.value["contentType"].is_string())
            content_type = options.value["contentType"].get<std::string>();

        const auto boundary = "----mantisbase" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count());
        std::string payload;
        if (options.value.contains("fields") && options.value["fields"].is_object()) {
            for (const auto &[key, value]: options.value["fields"].items()) {
                payload += "--" + boundary + "\r\n";
                payload += "Content-Disposition: form-data; name=\"" + key + "\"\r\n\r\n";
                payload += jsonText(value);
                payload += "\r\n";
            }
        }
        payload += "--" + boundary + "\r\n";
        payload += "Content-Disposition: form-data; name=\"" + field + "\"; filename=\"" + filename + "\"\r\n";
        payload += "Content-Type: " + content_type + "\r\n\r\n";
        payload += bytes;
        payload += "\r\n--" + boundary + "--\r\n";

        PreparedBody body;
        body.data = std::move(payload);
        body.contentType = "multipart/form-data; boundary=" + boundary;
        body.set = true;
        std::string method = "POST";
        if (options.value.contains("method") && options.value["method"].is_string())
            method = options.value["method"].get<std::string>();
        try {
            const auto result = perform(loop_->getLoop(), *parsed, method, options.value, &body, kScriptBodyLimit);
            auto response = responseJson(result, true);
            response["sent"] = bytes.size();
            pushJson(ctx, response);
        } catch (const std::exception &ex) {
            return fail(ctx, url, ex.what());
        }
        return 1;
    }

    duk_ret_t MbHttp::webSocket(duk_context *ctx) {
        if (duk_get_top(ctx) < 1 || !duk_is_string(ctx, 0))
            duk_error(ctx, DUK_ERR_TYPE_ERROR, "Expected a URL string");
        const std::string url = duk_get_string(ctx, 0);
        const auto options = readOptions(ctx, 1);
        std::shared_ptr<MbScriptWebSocket> socket;
        if (!options.error.empty()) {
            socket = std::shared_ptr<MbScriptWebSocket>(new MbScriptWebSocket());
            socket->impl_->error = options.error;
            socket->impl_->ready = true;
        } else {
            socket = withoutScriptLock([&] { return MbScriptWebSocket::open(*loop_, url, options.value); });
        }
        dukglue::types::DukType<std::shared_ptr<MbScriptWebSocket>>::push<std::shared_ptr<MbScriptWebSocket>>(
            ctx, socket);
        return 1;
    }

    duk_ret_t MbHttp::eventSource(duk_context *ctx) {
        if (duk_get_top(ctx) < 1 || !duk_is_string(ctx, 0))
            duk_error(ctx, DUK_ERR_TYPE_ERROR, "Expected a URL string");
        const std::string url = duk_get_string(ctx, 0);
        const auto options = readOptions(ctx, 1);
        std::shared_ptr<MbScriptEventSource> source;
        if (!options.error.empty()) {
            source = std::shared_ptr<MbScriptEventSource>(new MbScriptEventSource());
            source->impl_->error = options.error;
            source->impl_->failed = true;
        } else {
            source = withoutScriptLock([&] { return MbScriptEventSource::open(*loop_, url, options.value); });
        }
        dukglue::types::DukType<std::shared_ptr<MbScriptEventSource>>::push<std::shared_ptr<MbScriptEventSource>>(
            ctx, source);
        return 1;
    }
}

#endif // MB_SCRIPTING_ENABLED
