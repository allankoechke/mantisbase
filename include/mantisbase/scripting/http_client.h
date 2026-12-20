/**
 * @file http_client.h
 * @brief Script-facing HTTP, file, WebSocket, and SSE client.
 *
 * JavaScript sees the global `requests` object. The implementation uses Drogon on a private
 * event loop and does not expose that client to scripts.
 */

#ifndef MANTISBASE_SCRIPTING_HTTP_CLIENT_H
#define MANTISBASE_SCRIPTING_HTTP_CLIENT_H

#ifdef MB_SCRIPTING_ENABLED

#include <duktape.h>
#include <memory>
#include <string>

#include "../export.h"
#include "script_json.h"

namespace trantor {
    class EventLoopThread;
}

namespace mb {
    class MbScriptWebSocket : public std::enable_shared_from_this<MbScriptWebSocket> {
    public:
        static std::shared_ptr<MbScriptWebSocket> open(trantor::EventLoopThread &loop,
                                                       const std::string &url,
                                                       const nlohmann::json &options);
        ~MbScriptWebSocket();

        MbScriptWebSocket(const MbScriptWebSocket &) = delete;
        MbScriptWebSocket &operator=(const MbScriptWebSocket &) = delete;

        [[nodiscard]] bool connected() const;
        [[nodiscard]] std::string error() const;
        bool send(const std::string &data);
        bool sendJson(const MbScriptJson &body);
        duk_ret_t receive(duk_context *ctx);
        void close();

    private:
        friend class MbHttp;
        struct Impl;
        MbScriptWebSocket();
        std::unique_ptr<Impl> impl_;
    };

    class MbScriptEventSource : public std::enable_shared_from_this<MbScriptEventSource> {
    public:
        static std::shared_ptr<MbScriptEventSource> open(trantor::EventLoopThread &loop,
                                                         const std::string &url,
                                                         const nlohmann::json &options);
        ~MbScriptEventSource();

        MbScriptEventSource(const MbScriptEventSource &) = delete;
        MbScriptEventSource &operator=(const MbScriptEventSource &) = delete;

        [[nodiscard]] std::string error() const;
        duk_ret_t next(duk_context *ctx);
        void close();

    private:
        friend class MbHttp;
        struct Impl;
        MbScriptEventSource();
        std::unique_ptr<Impl> impl_;
    };

    /**
     * @brief Synchronous client exposed to scripts as the global `requests`.
     *
     * Calls block the script thread. The network runs on a separate loop, so a
     * request to this process does not deadlock the server. A script route must
     * not call back into another script route: the script lock is held until
     * the call returns.
     */
    class MANTISBASE_API MbHttp {
    public:
        MbHttp();
        ~MbHttp();

        MbHttp(const MbHttp &) = delete;
        MbHttp &operator=(const MbHttp &) = delete;

        duk_ret_t fetch(duk_context *ctx);
        duk_ret_t get(duk_context *ctx);
        duk_ret_t post(duk_context *ctx);
        duk_ret_t put(duk_context *ctx);
        duk_ret_t patch(duk_context *ctx);
        duk_ret_t httpDelete(duk_context *ctx);
        duk_ret_t download(duk_context *ctx);
        duk_ret_t upload(duk_context *ctx);
        duk_ret_t webSocket(duk_context *ctx);
        duk_ret_t eventSource(duk_context *ctx);

    private:
        std::unique_ptr<trantor::EventLoopThread> loop_;
    };
}

#endif // MB_SCRIPTING_ENABLED
#endif // MANTISBASE_SCRIPTING_HTTP_CLIENT_H
