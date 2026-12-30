#include "mantisbase/core/update.h"
#include "http_client.h"

#include "mantisbase/config.hpp"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

#include <wolfssl/ssl.h>
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace mb {
    namespace {
        constexpr std::uint32_t kLocalHeaderSig = 0x04034b50u;
        constexpr std::uint32_t kCentralHeaderSig = 0x02014b50u;
        constexpr std::uint32_t kEocdSig = 0x06054b50u;
        constexpr std::uint16_t kZip64ExtraId = 0x0001u;
        constexpr std::uint32_t kZip32Max = 0xffffffffu;
        constexpr std::size_t kMaxDownloadBytes = 256ull * 1024ull * 1024ull;
        constexpr int kMaxRedirects = 8;

        struct ParsedUrl {
            std::string scheme;
            std::string host;
            std::uint16_t port = 443;
            std::string path = "/";
            bool ssl = true;
        };

        struct HttpGetResult {
            int status = 0;
            std::string body;
            std::unordered_map<std::string, std::string> headers;
        };

        struct SemVer {
            int major = 0;
            int minor = 0;
            int patch = 0;
            std::vector<std::string> pre;
        };

        std::string toLowerCopy(std::string value) {
            std::ranges::transform(value, value.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return value;
        }

        std::string stripVersionPrefix(std::string version) {
            if (!version.empty() && (version.front() == 'v' || version.front() == 'V'))
                version.erase(version.begin());
            return version;
        }

        bool parseInt(const std::string &text, int &out) {
            if (text.empty())
                return false;
            int value = 0;
            for (const unsigned char c: text) {
                if (!std::isdigit(c))
                    return false;
                value = value * 10 + (c - '0');
            }
            out = value;
            return true;
        }

        std::optional<SemVer> parseSemVer(std::string version) {
            version = stripVersionPrefix(std::move(version));
            if (const auto plus = version.find('+'); plus != std::string::npos)
                version.resize(plus);

            SemVer parsed;
            std::string core = version;
            if (const auto dash = version.find('-'); dash != std::string::npos) {
                core = version.substr(0, dash);
                std::string pre = version.substr(dash + 1);
                std::stringstream ss(pre);
                std::string part;
                while (std::getline(ss, part, '.')) {
                    if (part.empty())
                        return std::nullopt;
                    parsed.pre.push_back(part);
                }
            }

            std::stringstream ss(core);
            std::string major;
            std::string minor;
            std::string patch;
            if (!std::getline(ss, major, '.') || !std::getline(ss, minor, '.') || !std::getline(ss, patch, '.'))
                return std::nullopt;
            if (ss.rdbuf()->in_avail() != 0)
                return std::nullopt;
            if (!parseInt(major, parsed.major) || !parseInt(minor, parsed.minor) || !parseInt(patch, parsed.patch))
                return std::nullopt;
            return parsed;
        }

        int comparePre(const std::vector<std::string> &left, const std::vector<std::string> &right) {
            if (left.empty() && right.empty())
                return 0;
            if (left.empty())
                return 1;
            if (right.empty())
                return -1;

            const auto n = std::min(left.size(), right.size());
            for (std::size_t i = 0; i < n; ++i) {
                int left_num = 0;
                int right_num = 0;
                const bool left_is_num = parseInt(left[i], left_num);
                const bool right_is_num = parseInt(right[i], right_num);
                if (left_is_num && right_is_num) {
                    if (left_num != right_num)
                        return left_num < right_num ? -1 : 1;
                    continue;
                }
                if (left_is_num != right_is_num)
                    return left_is_num ? -1 : 1;
                if (left[i] != right[i])
                    return left[i] < right[i] ? -1 : 1;
            }
            if (left.size() == right.size())
                return 0;
            return left.size() < right.size() ? -1 : 1;
        }

        std::optional<ParsedUrl> parseUrl(const std::string &url) {
            ParsedUrl parsed;
            const auto scheme_end = url.find("://");
            if (scheme_end == std::string::npos)
                return std::nullopt;
            parsed.scheme = toLowerCopy(url.substr(0, scheme_end));
            parsed.ssl = parsed.scheme == "https";
            if (parsed.scheme != "http" && parsed.scheme != "https")
                return std::nullopt;
            parsed.port = parsed.ssl ? 443 : 80;

            auto rest = url.substr(scheme_end + 3);
            const auto path_start = rest.find('/');
            std::string hostport = path_start == std::string::npos ? rest : rest.substr(0, path_start);
            parsed.path = path_start == std::string::npos ? "/" : rest.substr(path_start);
            if (parsed.path.empty())
                parsed.path = "/";

            if (hostport.empty())
                return std::nullopt;
            if (hostport.front() == '[') {
                const auto close = hostport.find(']');
                if (close == std::string::npos)
                    return std::nullopt;
                parsed.host = hostport.substr(1, close - 1);
                if (close + 1 < hostport.size() && hostport[close + 1] == ':') {
                    int port = 0;
                    if (!parseInt(hostport.substr(close + 2), port) || port <= 0 || port > 65535)
                        return std::nullopt;
                    parsed.port = static_cast<std::uint16_t>(port);
                }
            } else if (const auto colon = hostport.rfind(':'); colon != std::string::npos) {
                parsed.host = hostport.substr(0, colon);
                int port = 0;
                if (!parseInt(hostport.substr(colon + 1), port) || port <= 0 || port > 65535)
                    return std::nullopt;
                parsed.port = static_cast<std::uint16_t>(port);
            } else {
                parsed.host = hostport;
            }
            if (parsed.host.empty())
                return std::nullopt;
            return parsed;
        }

        std::string originString(const ParsedUrl &url) {
            std::string origin = url.scheme + "://" + url.host;
            const bool default_port = (url.ssl && url.port == 443) || (!url.ssl && url.port == 80);
            if (!default_port)
                origin += ":" + std::to_string(url.port);
            return origin;
        }

        std::optional<std::string> resolveRedirect(const ParsedUrl &current, const std::string &location) {
            if (location.empty())
                return std::nullopt;
            if (location.starts_with("http://") || location.starts_with("https://"))
                return location;
            if (location.starts_with("//"))
                return current.scheme + ":" + location;
            if (location.starts_with("/"))
                return originString(current) + location;

            auto base = current.path;
            const auto query = base.find('?');
            if (query != std::string::npos)
                base.resize(query);
            const auto slash = base.rfind('/');
            const auto dir = slash == std::string::npos ? std::string("/") : base.substr(0, slash + 1);
            return originString(current) + dir + location;
        }

        bool isRedirect(const int status) {
            return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
        }

        std::string githubToken() {
            auto token = getEnvOrDefault("MB_GITHUB_TOKEN", "");
            if (token.empty())
                token = getEnvOrDefault("GITHUB_TOKEN", "");
            return token;
        }

        bool shouldSendGithubToken(const ParsedUrl &url) {
            const auto host = toLowerCopy(url.host);
            return host == "api.github.com" || host == "github.com" || host.ends_with(".github.com");
        }

        std::string tlsErrorString(const int err) {
            char buf[160] = {};
            wolfSSL_ERR_error_string_n(static_cast<unsigned long>(err), buf, sizeof(buf));
            if (buf[0] == '\0')
                return "error " + std::to_string(err);
            return std::string(buf) + " (" + std::to_string(err) + ")";
        }

        bool loadCaFile(WOLFSSL_CTX *ctx, const char *path) {
            std::error_code ec;
            if (!fs::is_regular_file(path, ec))
                return false;
            return wolfSSL_CTX_load_verify_locations(ctx, path, nullptr) == WOLFSSL_SUCCESS;
        }

        struct TlsEnv {
            WOLFSSL_CTX *ctx = nullptr;
            std::string error;
        };

        const TlsEnv &tlsEnv() {
            static TlsEnv env;
            static std::once_flag once;
            std::call_once(once, [] {
                if (wolfSSL_Init() != WOLFSSL_SUCCESS) {
                    env.error = "wolfSSL_Init failed";
                    return;
                }
                env.ctx = wolfSSL_CTX_new(wolfSSLv23_client_method());
                if (env.ctx == nullptr) {
                    env.error = "Failed to create TLS context";
                    return;
                }
                wolfSSL_CTX_SetMinVersion(env.ctx, WOLFSSL_TLSV1_2);
                wolfSSL_CTX_set_verify(env.ctx, WOLFSSL_VERIFY_PEER, nullptr);

                bool loaded = false;
#ifdef WOLFSSL_SYS_CA_CERTS
                if (wolfSSL_CTX_load_system_CA_certs(env.ctx) == WOLFSSL_SUCCESS)
                    loaded = true;
#endif
                static constexpr const char *kCaFiles[] = {
                    "/etc/ssl/certs/ca-certificates.crt",
                    "/etc/pki/tls/certs/ca-bundle.crt",
                    "/etc/ssl/ca-bundle.pem",
                    "/etc/ssl/cert.pem",
                    "/etc/ssl/certs/ca-bundle.crt",
                    "/opt/homebrew/etc/ca-certificates/cert.pem",
                    "/usr/local/etc/openssl@3/cert.pem",
                    "/usr/local/etc/openssl/cert.pem",
                    "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
                };
                if (!loaded) {
                    for (const char *path: kCaFiles) {
                        if (loadCaFile(env.ctx, path)) {
                            loaded = true;
                            break;
                        }
                    }
                }
                if (!loaded) {
                    wolfSSL_CTX_free(env.ctx);
                    env.ctx = nullptr;
                    env.error = "TLS is unavailable: no CA certificates could be loaded";
                }
            });
            return env;
        }

#ifdef _WIN32
        using SocketHandle = SOCKET;
        constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
        void closeSocket(const SocketHandle fd) { closesocket(fd); }
        void ensureSockets() {
            static std::once_flag once;
            std::call_once(once, [] {
                WSADATA data{};
                WSAStartup(MAKEWORD(2, 2), &data);
            });
        }
#else
        using SocketHandle = int;
        constexpr SocketHandle kInvalidSocket = -1;
        void closeSocket(const SocketHandle fd) { close(fd); }
        void ensureSockets() {}
#endif

        void setSocketTimeout(const SocketHandle fd, const double timeout_sec) {
#ifdef _WIN32
            const DWORD ms = static_cast<DWORD>(std::max(1.0, timeout_sec) * 1000.0);
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&ms), sizeof(ms));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&ms), sizeof(ms));
#else
            timeval tv{};
            tv.tv_sec = static_cast<time_t>(timeout_sec);
            tv.tv_usec = static_cast<suseconds_t>((timeout_sec - static_cast<double>(tv.tv_sec)) * 1'000'000);
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
        }

        SocketHandle connectTcp(const ParsedUrl &url, const double timeout_sec) {
            ensureSockets();
            addrinfo hints{};
            hints.ai_socktype = SOCK_STREAM;
            hints.ai_family = AF_UNSPEC;
            addrinfo *result = nullptr;
            const auto port = std::to_string(url.port);
            const int rc = ::getaddrinfo(url.host.c_str(), port.c_str(), &hints, &result);
            if (rc != 0 || result == nullptr)
                throw MbException(502, "DNS lookup failed for " + url.host);

            SocketHandle fd = kInvalidSocket;
            for (auto *info = result; info != nullptr; info = info->ai_next) {
                fd = ::socket(info->ai_family, info->ai_socktype, info->ai_protocol);
                if (fd == kInvalidSocket)
                    continue;
                setSocketTimeout(fd, timeout_sec);
                if (::connect(fd, info->ai_addr, static_cast<int>(info->ai_addrlen)) == 0)
                    break;
                closeSocket(fd);
                fd = kInvalidSocket;
            }
            ::freeaddrinfo(result);
            if (fd == kInvalidSocket)
                throw MbException(502, "Could not connect to " + url.host);
            return fd;
        }

        std::string decodeChunked(const std::string &input, const std::size_t max_bytes) {
            std::string output;
            std::size_t pos = 0;
            while (pos < input.size()) {
                const auto line_end = input.find("\r\n", pos);
                if (line_end == std::string::npos)
                    throw MbException(502, "Chunked HTTP response is truncated");
                auto size_text = input.substr(pos, line_end - pos);
                if (const auto semi = size_text.find(';'); semi != std::string::npos)
                    size_text.resize(semi);
                std::size_t chunk = 0;
                try {
                    chunk = std::stoul(size_text, nullptr, 16);
                } catch (...) {
                    throw MbException(502, "Chunked HTTP response has an invalid size");
                }
                pos = line_end + 2;
                if (chunk == 0)
                    break;
                if (pos + chunk + 2 > input.size())
                    throw MbException(502, "Chunked HTTP response is truncated");
                if (output.size() + chunk > max_bytes)
                    throw MbException(502, "GitHub response exceeds the download size limit");
                output.append(input, pos, chunk);
                pos += chunk + 2;
            }
            return output;
        }

        HttpGetResult parseHttpResponse(const std::string &raw, const std::size_t max_bytes) {
            const auto header_end = raw.find("\r\n\r\n");
            if (header_end == std::string::npos)
                throw MbException(502, "HTTP response is missing headers");

            HttpGetResult result;
            std::istringstream headers(raw.substr(0, header_end));
            std::string status_line;
            std::getline(headers, status_line);
            if (!status_line.empty() && status_line.back() == '\r')
                status_line.pop_back();
            std::istringstream status_ss(status_line);
            std::string http_version;
            status_ss >> http_version >> result.status;
            if (result.status <= 0)
                throw MbException(502, "HTTP response status is invalid");

            std::string line;
            while (std::getline(headers, line)) {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                const auto colon = line.find(':');
                if (colon == std::string::npos)
                    continue;
                auto key = toLowerCopy(line.substr(0, colon));
                auto value = line.substr(colon + 1);
                while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
                    value.erase(value.begin());
                result.headers[key] = value;
            }

            std::string body = raw.substr(header_end + 4);
            const auto encoding = result.headers.contains("transfer-encoding")
                                      ? toLowerCopy(result.headers["transfer-encoding"])
                                      : "";
            if (encoding.find("chunked") != std::string::npos)
                body = decodeChunked(body, max_bytes);
            else if (result.headers.contains("content-length")) {
                const auto expected = static_cast<std::size_t>(std::stoull(result.headers["content-length"]));
                if (body.size() < expected)
                    throw MbException(502, "HTTP response body is truncated");
                body.resize(expected);
            }
            if (body.size() > max_bytes)
                throw MbException(502, "GitHub response exceeds the download size limit");
            result.body = std::move(body);
            return result;
        }

        void writeAll(const SocketHandle fd, WOLFSSL *ssl, const std::string &data) {
            std::size_t sent = 0;
            while (sent < data.size()) {
                const int n = ssl != nullptr
                                  ? wolfSSL_write(ssl, data.data() + sent, static_cast<int>(data.size() - sent))
                                  : static_cast<int>(::send(fd, data.data() + sent, data.size() - sent, 0));
                if (n <= 0)
                    throw MbException(502, "Failed to write the HTTP request");
                sent += static_cast<std::size_t>(n);
            }
        }

        std::string readAll(const SocketHandle fd, WOLFSSL *ssl, const std::size_t max_bytes,
                            const bool stop_on_timeout = false) {
            std::string raw;
            char buf[16 * 1024];
            while (true) {
                const int n = ssl != nullptr
                                  ? wolfSSL_read(ssl, buf, sizeof(buf))
                                  : static_cast<int>(::recv(fd, buf, sizeof(buf), 0));
                if (n > 0) {
                    if (raw.size() + static_cast<std::size_t>(n) > max_bytes + 64 * 1024)
                        throw MbException(502, "GitHub response exceeds the download size limit");
                    raw.append(buf, static_cast<std::size_t>(n));
                    continue;
                }
                if (ssl != nullptr) {
                    const int err = wolfSSL_get_error(ssl, n);
                    if (err == WOLFSSL_ERROR_ZERO_RETURN || n == 0)
                        break;
                    if (n < 0 && (err == WOLFSSL_ERROR_WANT_READ || err == WOLFSSL_ERROR_WANT_WRITE)) {
                        // Sockets are blocking, so this means the socket timeout fired.
                        if (stop_on_timeout)
                            throw MbException(502, "Timed out reading the HTTP response");
                        continue;
                    }
                    if (!raw.empty())
                        break;
                    throw MbException(502, "TLS read failed: " + tlsErrorString(err));
                }
                if (n == 0)
                    break;
                throw MbException(502, "Failed to read the HTTP response");
            }
            return raw;
        }

        /// `form` is null for GitHub downloads; otherwise a plain JSON API call.
        HttpGetResult httpGetOnce(const ParsedUrl &url, const double timeout, const std::size_t max_bytes,
                                  const std::string *form = nullptr) {
            const SocketHandle fd = connectTcp(url, timeout);
            WOLFSSL *ssl = nullptr;
            try {
                if (url.ssl) {
                    const auto &tls = tlsEnv();
                    if (tls.ctx == nullptr)
                        throw MbException(502, tls.error.empty() ? "TLS is unavailable" : tls.error);
                    ssl = wolfSSL_new(tls.ctx);
                    if (ssl == nullptr)
                        throw MbException(502, "Failed to create TLS session");
                    wolfSSL_set_fd(ssl, static_cast<int>(fd));
#ifdef HAVE_SNI
                    if (url.host.size() <= 255 &&
                        wolfSSL_UseSNI(ssl, WOLFSSL_SNI_HOST_NAME, url.host.c_str(),
                                       static_cast<unsigned short>(url.host.size())) != WOLFSSL_SUCCESS) {
                        throw MbException(502, "Failed to set TLS server name");
                    }
#endif
                    if (wolfSSL_check_domain_name(ssl, url.host.c_str()) != WOLFSSL_SUCCESS)
                        throw MbException(502, "Failed to set TLS hostname check");
                    if (wolfSSL_connect(ssl) != WOLFSSL_SUCCESS) {
                        const int err = wolfSSL_get_error(ssl, -1);
                        throw MbException(502, "TLS handshake failed: " + tlsErrorString(err));
                    }
                }

                std::ostringstream req;
                req << (form != nullptr && !form->empty() ? "POST " : "GET ") << url.path << " HTTP/1.1\r\n";
                req << "Host: " << url.host;
                const bool default_port = (url.ssl && url.port == 443) || (!url.ssl && url.port == 80);
                if (!default_port)
                    req << ":" << url.port;
                req << "\r\n";
                req << "User-Agent: mantisbase/" << MantisBase::appVersion() << "\r\n";
                if (form != nullptr) {
                    req << "Accept: application/json\r\n";
                    req << "Connection: close\r\n";
                    if (!form->empty()) {
                        req << "Content-Type: application/x-www-form-urlencoded\r\n";
                        req << "Content-Length: " << form->size() << "\r\n";
                    }
                    req << "\r\n" << *form;
                } else {
                    req << "Accept: application/vnd.github+json, application/octet-stream, */*\r\n";
                    req << "X-GitHub-Api-Version: 2022-11-28\r\n";
                    req << "Connection: close\r\n";
                    if (const auto token = githubToken(); !token.empty() && shouldSendGithubToken(url))
                        req << "Authorization: Bearer " << token << "\r\n";
                    req << "\r\n";
                }
                writeAll(fd, ssl, req.str());
                const auto raw = readAll(fd, ssl, max_bytes, form != nullptr);
                if (ssl != nullptr) {
                    wolfSSL_free(ssl);
                    ssl = nullptr;
                }
                closeSocket(fd);
                return parseHttpResponse(raw, max_bytes);
            } catch (...) {
                if (ssl != nullptr)
                    wolfSSL_free(ssl);
                closeSocket(fd);
                throw;
            }
        }

        HttpGetResult httpGet(const std::string &start_url, const double timeout, const std::size_t max_bytes) {
            auto parsed = parseUrl(start_url);
            if (!parsed)
                throw MbException(500, std::format("Invalid update URL `{}`", start_url));

            HttpGetResult result;
            ParsedUrl current = *parsed;
            for (int hop = 0; hop <= kMaxRedirects; ++hop) {
                result = httpGetOnce(current, timeout, max_bytes);
                if (!isRedirect(result.status))
                    return result;
                const auto location = result.headers.contains("location") ? result.headers["location"] : "";
                const auto next = resolveRedirect(current, location);
                if (!next)
                    throw MbException(502, "GitHub returned an invalid redirect");
                auto next_parsed = parseUrl(*next);
                if (!next_parsed)
                    throw MbException(502, "GitHub returned an invalid redirect URL");
                current = *next_parsed;
            }
            throw MbException(502, "Too many redirects while fetching the GitHub release");
        }

        json parseJsonBody(const HttpGetResult &result, const std::string &what) {
            if (result.status == 403 || result.status == 429) {
                throw MbException(502, "GitHub rate-limited the update check. Set GITHUB_TOKEN and retry.");
            }
            if (result.status == 404)
                throw MbException(404, std::format("GitHub {} was not found", what));
            if (result.status < 200 || result.status >= 300)
                throw MbException(502, std::format("GitHub {} failed with HTTP {}", what, result.status));
            try {
                return json::parse(result.body);
            } catch (const json::parse_error &) {
                throw MbException(502, std::format("GitHub {} returned invalid JSON", what));
            }
        }

        std::string githubApiBase() {
            auto base = getEnvOrDefault("MB_UPDATE_GITHUB_API", "https://api.github.com");
            while (!base.empty() && base.back() == '/')
                base.pop_back();
            return base;
        }

        std::string githubRepo() {
            return getEnvOrDefault("MB_UPDATE_REPO", "allankoechke/mantisbase");
        }

        json fetchLatestRelease(const bool include_prerelease) {
            const auto base = githubApiBase();
            const auto repo = githubRepo();
            if (!include_prerelease) {
                const auto result = httpGet(base + "/repos/" + repo + "/releases/latest", 15.0, 2 * 1024 * 1024);
                return parseJsonBody(result, "latest release");
            }

            const auto result = httpGet(base + "/repos/" + repo + "/releases?per_page=30", 15.0, 4 * 1024 * 1024);
            const auto releases = parseJsonBody(result, "release list");
            if (!releases.is_array())
                throw MbException(502, "GitHub release list was not an array");
            for (const auto &release: releases) {
                if (release.value("draft", false))
                    continue;
                return release;
            }
            throw MbException(404, "No GitHub releases were found");
        }

        std::uint16_t read16(const std::string &data, std::size_t &pos) {
            if (pos + 2 > data.size())
                throw MbException(400, "Release archive is truncated");
            const auto value = static_cast<std::uint16_t>(
                static_cast<unsigned char>(data[pos]) |
                (static_cast<unsigned char>(data[pos + 1]) << 8));
            pos += 2;
            return value;
        }

        std::uint32_t read32(const std::string &data, std::size_t &pos) {
            if (pos + 4 > data.size())
                throw MbException(400, "Release archive is truncated");
            const auto value = static_cast<std::uint32_t>(static_cast<unsigned char>(data[pos])) |
                               (static_cast<std::uint32_t>(static_cast<unsigned char>(data[pos + 1])) << 8) |
                               (static_cast<std::uint32_t>(static_cast<unsigned char>(data[pos + 2])) << 16) |
                               (static_cast<std::uint32_t>(static_cast<unsigned char>(data[pos + 3])) << 24);
            pos += 4;
            return value;
        }

        std::uint64_t read64(const std::string &data, std::size_t &pos) {
            const auto lo = read32(data, pos);
            const auto hi = read32(data, pos);
            return static_cast<std::uint64_t>(lo) | (static_cast<std::uint64_t>(hi) << 32);
        }

        std::string readBytes(const std::string &data, std::size_t &pos, const std::size_t count) {
            if (pos + count > data.size())
                throw MbException(400, "Release archive is truncated");
            std::string out = data.substr(pos, count);
            pos += count;
            return out;
        }

        void applyZip64Sizes(const std::string &extra, std::uint32_t &comp32, std::uint32_t &uncomp32,
                             std::uint32_t &offset32, std::uint64_t &comp, std::uint64_t &uncomp,
                             std::uint64_t &offset) {
            std::size_t pos = 0;
            while (pos + 4 <= extra.size()) {
                const auto id = read16(extra, pos);
                const auto field = read16(extra, pos);
                if (pos + field > extra.size())
                    throw MbException(400, "Release archive extra field is truncated");
                if (id == kZip64ExtraId) {
                    std::size_t extra_pos = pos;
                    if (uncomp32 == kZip32Max)
                        uncomp = read64(extra, extra_pos);
                    if (comp32 == kZip32Max)
                        comp = read64(extra, extra_pos);
                    if (offset32 == kZip32Max)
                        offset = read64(extra, extra_pos);
                    (void) extra_pos;
                }
                pos += field;
            }
            if (comp32 != kZip32Max)
                comp = comp32;
            if (uncomp32 != kZip32Max)
                uncomp = uncomp32;
            if (offset32 != kZip32Max)
                offset = offset32;
        }

        std::string inflateRaw(const std::string &input, const std::uint64_t expected) {
            if (expected > kMaxDownloadBytes)
                throw MbException(400, "Release archive entry is too large");
            std::string output(static_cast<std::size_t>(expected), '\0');
            z_stream strm{};
            strm.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data()));
            strm.avail_in = static_cast<uInt>(input.size());
            strm.next_out = reinterpret_cast<Bytef *>(output.data());
            strm.avail_out = static_cast<uInt>(output.size());
            if (inflateInit2(&strm, -MAX_WBITS) != Z_OK)
                throw MbException(500, "Could not start zlib inflate for the release archive");
            const int rc = inflate(&strm, Z_FINISH);
            inflateEnd(&strm);
            if (rc != Z_STREAM_END || strm.total_out != expected)
                throw MbException(400, "Release archive entry could not be decompressed");
            return output;
        }

        bool isReleaseBinaryName(const std::string &name) {
            const auto slash = name.find_last_of("/\\");
            const auto base = slash == std::string::npos ? name : name.substr(slash + 1);
            const auto lower = toLowerCopy(base);
            return lower == "mantisbase" || lower == "mantisbase.exe";
        }

        std::string readFileBytes(const fs::path &path) {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                throw MbException(400, std::format("Could not open `{}`", path.string()));
            in.seekg(0, std::ios::end);
            const auto size = in.tellg();
            if (size < 0)
                throw MbException(400, std::format("Could not read `{}`", path.string()));
            if (static_cast<std::uint64_t>(size) > kMaxDownloadBytes)
                throw MbException(400, "Release archive is too large");
            std::string data(static_cast<std::size_t>(size), '\0');
            in.seekg(0, std::ios::beg);
            in.read(data.data(), size);
            if (!in)
                throw MbException(400, std::format("Could not read `{}`", path.string()));
            return data;
        }

        fs::path makeTempDir() {
            const auto dir = fs::temp_directory_path() / ("mantisbase-update-" + generateShortId(10));
            fs::create_directories(dir);
            return dir;
        }

        void downloadToFile(const std::string &url, const fs::path &path) {
            const auto result = httpGet(url, 120.0, kMaxDownloadBytes);
            if (result.status < 200 || result.status >= 300)
                throw MbException(502, std::format("Download failed with HTTP {}", result.status));
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (!out)
                throw MbException(500, std::format("Could not write `{}`", path.string()));
            out.write(result.body.data(), static_cast<std::streamsize>(result.body.size()));
            if (!out)
                throw MbException(500, std::format("Could not write `{}`", path.string()));
        }

        bool stdinIsTty() {
#ifdef _WIN32
            return GetConsoleWindow() != nullptr;
#else
            return isatty(STDIN_FILENO) != 0;
#endif
        }

        bool confirmApply(const UpdateCheck &check, const fs::path &target) {
            std::cout << "Replace " << target.string() << " with " << check.latest_tag
                      << " (" << check.asset_name << ")? [y/N] " << std::flush;
            std::string answer;
            if (!std::getline(std::cin, answer))
                return false;
            answer = toLowerCopy(answer);
            return answer == "y" || answer == "yes";
        }
    } // namespace

    OutboundResponse sendOutboundRequest(const std::string &url, const std::string &form, const double timeout) {
        if (std::ranges::any_of(url, [](const unsigned char c) { return c <= 0x20 || c == 0x7f; }))
            throw std::runtime_error("Invalid URL");
        const auto parsed = parseUrl(url);
        if (!parsed)
            throw std::runtime_error("Invalid URL `" + url + "`");
        try {
            auto result = httpGetOnce(*parsed, timeout, 2 * 1024 * 1024, &form);
            return {result.status, std::move(result.body)};
        } catch (const std::exception &e) {
            throw std::runtime_error(std::string("Request to ") + parsed->host + " failed: " + e.what());
        }
    }

    int compareReleaseVersions(const std::string &left, const std::string &right) {
        const auto a = parseSemVer(left);
        const auto b = parseSemVer(right);
        if (!a || !b) {
            const auto left_stripped = stripVersionPrefix(left);
            const auto right_stripped = stripVersionPrefix(right);
            if (left_stripped == right_stripped)
                return 0;
            return left_stripped < right_stripped ? -1 : 1;
        }
        if (a->major != b->major)
            return a->major < b->major ? -1 : 1;
        if (a->minor != b->minor)
            return a->minor < b->minor ? -1 : 1;
        if (a->patch != b->patch)
            return a->patch < b->patch ? -1 : 1;
        return comparePre(a->pre, b->pre);
    }

    std::string currentReleasePlatform() {
#if defined(_WIN32)
        const char *os = "windows";
#elif defined(__APPLE__)
        const char *os = "darwin";
#else
        const char *os = "linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        const char *arch = "aarch64";
#elif defined(__x86_64__) || defined(_M_X64)
        const char *arch = "x86_64";
#else
        throw MbException(400, "Self-update is not supported on this CPU architecture");
#endif
        if (std::string(os) == "darwin" && std::string(arch) != "aarch64")
            throw MbException(400, "Official Darwin builds are Apple Silicon only");
        return std::string(os) + "-" + arch;
    }

    std::string releaseAssetName(const std::string &tag, const std::string &platform) {
        const auto normalized = tag.starts_with('v') || tag.starts_with('V') ? tag : "v" + tag;
        return "mantisbase_" + normalized + "_" + platform + ".zip";
    }

    UpdateCheck updateCheckFromReleaseJson(const json &release, const std::string &current_version,
                                           const std::string &platform) {
        if (!release.is_object())
            throw MbException(502, "GitHub release payload was not an object");

        UpdateCheck check;
        check.current_version = current_version;
        check.latest_tag = release.value("tag_name", "");
        check.latest_version = stripVersionPrefix(check.latest_tag);
        check.release_url = release.value("html_url", "");
        check.release_notes = release.value("body", "");
        check.prerelease = release.value("prerelease", false);
        check.platform = platform;
        check.asset_name = releaseAssetName(check.latest_tag, platform);

        if (check.latest_tag.empty())
            throw MbException(502, "GitHub release is missing tag_name");

        if (release.contains("assets") && release["assets"].is_array()) {
            for (const auto &asset: release["assets"]) {
                if (asset.value("name", "") == check.asset_name) {
                    check.download_url = asset.value("browser_download_url", "");
                    break;
                }
            }
        }
        if (check.download_url.empty()) {
            throw MbException(404, std::format("Release {} has no asset `{}`",
                                               check.latest_tag, check.asset_name));
        }

        check.update_available = compareReleaseVersions(check.latest_version, current_version) > 0;
        return check;
    }

    UpdateCheck checkForUpdate(const UpdateOptions &options) {
        const auto platform = currentReleasePlatform();
        const auto release = fetchLatestRelease(options.include_prerelease);
        return updateCheckFromReleaseJson(release, MantisBase::appVersion(), platform);
    }

    void extractReleaseBinary(const fs::path &archive, const fs::path &destination) {
        const auto data = readFileBytes(archive);
        if (data.size() < 22)
            throw MbException(400, "Release archive is not a zip file");

        std::size_t eocd = std::string::npos;
        const auto scan_from = data.size() > 22 + 65535 ? data.size() - (22 + 65535) : 0;
        for (std::size_t i = data.size() - 22; i + 1 > scan_from; --i) {
            std::size_t pos = i;
            if (read32(data, pos) == kEocdSig) {
                eocd = i;
                break;
            }
            if (i == 0)
                break;
        }
        if (eocd == std::string::npos)
            throw MbException(400, "Release archive is not a zip file");

        std::size_t pos = eocd + 10;
        const auto entry_count = read16(data, pos);
        pos = eocd + 16;
        const auto cd_offset = read32(data, pos);
        if (cd_offset >= data.size())
            throw MbException(400, "Release archive central directory is truncated");

        pos = cd_offset;
        std::optional<std::string> binary;
        for (std::uint16_t i = 0; i < entry_count; ++i) {
            if (read32(data, pos) != kCentralHeaderSig)
                throw MbException(400, "Release archive central directory is invalid");
            pos += 6; // versions and flags
            const auto method = read16(data, pos);
            pos += 4; // time/date
            const auto crc = read32(data, pos);
            auto comp32 = read32(data, pos);
            auto uncomp32 = read32(data, pos);
            const auto name_len = read16(data, pos);
            const auto extra_len = read16(data, pos);
            const auto comment_len = read16(data, pos);
            pos += 8; // disk start, attrs
            auto offset32 = read32(data, pos);
            const auto name = readBytes(data, pos, name_len);
            const auto extra = readBytes(data, pos, extra_len);
            pos += comment_len;

            std::uint64_t comp = comp32;
            std::uint64_t uncomp = uncomp32;
            std::uint64_t local_offset = offset32;
            applyZip64Sizes(extra, comp32, uncomp32, offset32, comp, uncomp, local_offset);

            if (!isReleaseBinaryName(name))
                continue;
            if (method != 0 && method != 8)
                throw MbException(400, "Release archive uses an unsupported compression method");
            if (local_offset + 30 > data.size())
                throw MbException(400, "Release archive local header is truncated");

            std::size_t local = static_cast<std::size_t>(local_offset);
            if (read32(data, local) != kLocalHeaderSig)
                throw MbException(400, "Release archive local header is invalid");
            local += 22;
            const auto local_name_len = read16(data, local);
            const auto local_extra_len = read16(data, local);
            local += local_name_len + local_extra_len;
            if (local + comp > data.size())
                throw MbException(400, "Release archive entry is truncated");
            const auto compressed = data.substr(local, static_cast<std::size_t>(comp));
            std::string uncompressed = method == 0 ? compressed : inflateRaw(compressed, uncomp);
            if (uncompressed.size() != uncomp)
                throw MbException(400, "Release archive entry size mismatch");
            const auto actual_crc = crc32(0, reinterpret_cast<const Bytef *>(uncompressed.data()),
                                          static_cast<uInt>(uncompressed.size()));
            if (actual_crc != crc)
                throw MbException(400, "Release archive checksum mismatch");
            binary = std::move(uncompressed);
            break;
        }

        if (!binary)
            throw MbException(400, "Release archive does not contain a mantisbase binary");

        if (destination.has_parent_path())
            fs::create_directories(destination.parent_path());
        std::ofstream out(destination, std::ios::binary | std::ios::trunc);
        if (!out)
            throw MbException(500, std::format("Could not write `{}`", destination.string()));
        out.write(binary->data(), static_cast<std::streamsize>(binary->size()));
        if (!out)
            throw MbException(500, std::format("Could not write `{}`", destination.string()));
    }

    fs::path currentExecutablePath() {
#ifdef _WIN32
        std::wstring buffer(MAX_PATH, L'\0');
        DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        while (size == buffer.size()) {
            buffer.resize(buffer.size() * 2);
            size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        }
        if (size == 0)
            throw MbException(500, "Could not resolve the current executable path");
        buffer.resize(size);
        return fs::weakly_canonical(fs::path(buffer));
#elif defined(__APPLE__)
        std::uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);
        std::string buffer(size, '\0');
        if (_NSGetExecutablePath(buffer.data(), &size) != 0)
            throw MbException(500, "Could not resolve the current executable path");
        return fs::weakly_canonical(fs::path(buffer.c_str()));
#else
        std::error_code ec;
        const auto path = fs::read_symlink("/proc/self/exe", ec);
        if (ec)
            throw MbException(500, "Could not resolve the current executable path");
        return fs::weakly_canonical(path);
#endif
    }

    bool runningInDocker() {
        if (!getEnvOrDefault("MB_IN_DOCKER", "").empty())
            return true;
        std::error_code ec;
        return fs::exists("/.dockerenv", ec);
    }

    void replaceExecutable(const fs::path &target, const fs::path &staged_binary) {
        if (!fs::exists(staged_binary) || !fs::is_regular_file(staged_binary))
            throw MbException(400, std::format("Staged binary `{}` is missing", staged_binary.string()));

        const auto parent = target.has_parent_path() ? target.parent_path() : fs::current_path();
        fs::create_directories(parent);
        auto staged = parent / (target.filename().string() + ".new");
        std::error_code ec;
        fs::remove(staged, ec);
        fs::copy_file(staged_binary, staged, fs::copy_options::overwrite_existing);

#ifndef _WIN32
        fs::permissions(staged,
                        fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                            fs::perms::others_read | fs::perms::others_exec,
                        fs::perm_options::replace);
        fs::rename(staged, target, ec);
        if (ec) {
            fs::remove(staged);
            throw MbException(500, std::format("Could not replace `{}`: {}", target.string(), ec.message()));
        }
#else
        auto backup = target;
        backup += ".old";
        fs::remove(backup, ec);
        if (fs::exists(target)) {
            fs::rename(target, backup, ec);
            if (ec) {
                fs::remove(staged);
                throw MbException(500, std::format("Could not move the current binary aside: {}", ec.message()));
            }
        }
        fs::rename(staged, target, ec);
        if (ec) {
            std::error_code restore_ec;
            if (fs::exists(backup))
                fs::rename(backup, target, restore_ec);
            fs::remove(staged);
            throw MbException(500, std::format("Could not replace `{}`: {}", target.string(), ec.message()));
        }
#endif
    }

    fs::path applyUpdate(const UpdateCheck &check, const UpdateOptions &options) {
        if (runningInDocker() && options.executable.empty()) {
            throw MbException(400,
                              "This process is running in Docker. Pull a newer image instead of replacing the binary.");
        }
        if (check.download_url.empty())
            throw MbException(400, "Update check is missing a download URL");

        const auto target = options.executable.empty() ? currentExecutablePath() : fs::absolute(options.executable);
        const auto temp = makeTempDir();
        try {
            const auto archive = temp / check.asset_name;
            const auto extracted = temp / target.filename();
            downloadToFile(check.download_url, archive);
            extractReleaseBinary(archive, extracted);
            replaceExecutable(target, extracted);
            fs::remove_all(temp);
            return target;
        } catch (...) {
            std::error_code ec;
            fs::remove_all(temp, ec);
            throw;
        }
    }

    int runUpdateCommand(const UpdateOptions &options) {
        const auto check = checkForUpdate(options);
        const bool should_apply = !options.check_only && (check.update_available || options.force);

        if (options.json_output) {
            json payload = check.toJson();
            payload["applied"] = false;
            if (should_apply) {
                if (!options.assume_yes)
                    throw MbException(400, "`update --json` requires `--yes` to apply a release");
                const auto path = applyUpdate(check, options);
                payload["applied"] = true;
                payload["path"] = path.string();
                payload["restart_required"] = true;
            }
            std::cout << payload.dump(2) << std::endl;
            return 0;
        }

        std::cout << "Current version: " << check.current_version << std::endl;
        std::cout << "Latest version:  " << check.latest_tag
                  << (check.prerelease ? " (pre-release)" : "") << std::endl;
        std::cout << "Platform:        " << check.platform << std::endl;
        if (!check.release_url.empty())
            std::cout << "Release:         " << check.release_url << std::endl;

        if (!check.update_available && !options.force) {
            std::cout << "MantisBase is up to date." << std::endl;
            return 0;
        }

        if (check.update_available)
            std::cout << "Update available: " << check.asset_name << std::endl;
        else
            std::cout << "Reinstalling " << check.latest_tag << " because --force was set." << std::endl;

        if (options.check_only)
            return 0;

        const auto target = options.executable.empty() ? currentExecutablePath() : fs::absolute(options.executable);
        if (!options.assume_yes) {
            if (!stdinIsTty())
                throw MbException(400, "Pass --yes to apply the update when stdin is not a terminal");
            if (!confirmApply(check, target)) {
                std::cout << "Update cancelled." << std::endl;
                return 0;
            }
        }

        UpdateOptions apply_options = options;
        apply_options.executable = target;
        const auto path = applyUpdate(check, apply_options);
        std::cout << "Updated " << path.string() << " to " << check.latest_tag << "." << std::endl;
        std::cout << "Restart mantisbase to run the new version." << std::endl;
        return 0;
    }
} // namespace mb
