/**
 * @file ws.h
 * @brief WebSocket realtime manager and controller for `/api/v1/realtime/ws`.
 *
 * Mirrors the SSE two-phase flow:
 * - **Connect** (`handleNewConnection`): optional auth, welcome `{ type, client_id, topics: [] }`.
 * - **Subscribe** (`handleNewMessage`): optional `token`, topic replace, ack with `denied[]`.
 *
 * Also supports `{ "type": "auth", "token": "..." }` as a token-only upgrade alias.
 *
 * @see realtime_session.h
 * @see sse.h
 * @see realtime.h
 */

#ifndef MANTISBASE_WS_H
#define MANTISBASE_WS_H

#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <drogon/WebSocketController.h>
#include <trantor/net/TcpConnection.h>
#include <nlohmann/json.hpp>
#include <mantisbase/mantis.h>

#include "realtime_hub.h"
#include "realtime_session.h"

namespace mb {
    using json = nlohmann::json;

    /**
     * @brief Tracks WebSocket connections, topic indexes, and broadcasts change events.
     *
     * Thread-safe. One instance is owned by @ref MbSSEMgr and shares the SSE cleanup loop
     * via @ref cleanupStaleConnections.
     */
    class MANTISBASE_API MbWSMgr {
    public:
        explicit MbWSMgr(const MantisBase&);
        ~MbWSMgr();

        /** Register a new connection and its session snapshot. Closes with 1008 if at capacity. */
        void addConnection(const drogon::WebSocketConnectionPtr &conn,
                           RealtimeWsSession session,
                           trantor::TcpConnectionPtr tcp_conn = nullptr);

        /** Remove connection from topic indexes and session map. */
        void removeConnection(const drogon::WebSocketConnectionPtr &conn);

        /** Replace the connection's topic set (subscribe replaces, does not merge). */
        void setTopics(const drogon::WebSocketConnectionPtr &conn,
                       const std::vector<std::string> &topics);

        /** Remove specific topics from a connection without affecting others. */
        void unsubscribe(const drogon::WebSocketConnectionPtr &conn,
                         const std::vector<std::string> &topics);

        /** Deliver a formatted change event to all connections subscribed to the matching topic. */
        void broadcastChange(const json &change_event);

        /** @return Number of active WebSocket sessions. */
        size_t connectionCount();

        /**
         * @brief Close expired, idle, or connect-only sessions.
         * @param app Application instance (auth expiry checks).
         * @param now Current steady clock time (shared with SSE cleanup).
         */
        void cleanupStaleConnections(const MantisBase &app,
                                     std::chrono::steady_clock::time_point now);

        /** @return Session snapshot for a connection, if present. */
        std::optional<RealtimeWsSession> getSession(const drogon::WebSocketConnectionPtr &conn);

        void updateSession(const drogon::WebSocketConnectionPtr &conn, const RealtimeWsSession &session);

        /** Bump last-activity for a connection, postponing its idle timeout. */
        void updateActivity(const drogon::WebSocketConnectionPtr &conn);

    private:
        /** Lets queued outbound frames reach the manager; cleared when it is destroyed. */
        struct OutboundLink {
            std::mutex mutex;
            MbWSMgr *mgr{nullptr};
        };

        std::mutex m_mutex;
        std::unordered_map<drogon::WebSocketConnectionPtr, RealtimeWsSession> m_sessions;
        const MantisBase& m_app;
        std::shared_ptr<OutboundLink> m_link;
    };

    /**
     * @brief Drogon WebSocket controller for the realtime endpoint.
     *
     * Registered at `WS /api/v1/realtime/ws`. Disabled when `MB_DISABLE_REALTIME_WS` is truthy.
     */
    class MbRealtimeWSController : public drogon::WebSocketController<MbRealtimeWSController, false> {
    private:
        const MantisBase& m_app;

    public:
        explicit MbRealtimeWSController(const MantisBase& app) : m_app(app) {}

        /** Handle subscribe, unsubscribe, ping, and auth-upgrade messages. */
        void handleNewMessage(const drogon::WebSocketConnectionPtr &,
                              std::string &&,
                              const drogon::WebSocketMessageType &) override;

        /** Optional auth at connect; sends welcome with `client_id` and empty `topics`. */
        void handleNewConnection(const drogon::HttpRequestPtr &,
                                 const drogon::WebSocketConnectionPtr &) override;

        /** Tear down session state when the client disconnects. */
        void handleConnectionClosed(const drogon::WebSocketConnectionPtr &) override;

        WS_PATH_LIST_BEGIN
        WS_PATH_ADD("/api/v1/realtime/ws");
        WS_PATH_LIST_END
    };
}

#endif // MANTISBASE_WS_H
