#include <algorithm>

#include "../../include/mantisbase/core/ws.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/core/sse.h"
#include "../../include/mantisbase/core/realtime_hub.h"
#include "../../include/mantisbase/core/realtime_session.h"
#include "../../include/mantisbase/utils/utils.h"

namespace mb {

    MbWSMgr::MbWSMgr(const MantisBase& app) : m_app(app), m_link(std::make_shared<OutboundLink>()) {
        m_link->mgr = this;
    }

    MbWSMgr::~MbWSMgr() {
        std::lock_guard lock(m_link->mutex);
        m_link->mgr = nullptr;
    }

    void MbWSMgr::addConnection(const drogon::WebSocketConnectionPtr &conn,
                                RealtimeWsSession session,
                                trantor::TcpConnectionPtr tcp_conn) {
        auto &hub = m_app.router().sseMgr().hub();
        const auto caps = hub.limits();
        const auto client_id = session.client_id;
        const auto auth = session.auth;

        auto outbound = std::make_shared<RealtimeOutbound>(
            RealtimeTransport::WebSocket,
            [conn, link = m_link](const RealtimeFrame &frame) {
                if (!conn || !conn->connected() || !frame.ws_payload) {
                    return false;
                }
                {
                    std::lock_guard lock(link->mutex);
                    if (link->mgr) {
                        link->mgr->updateActivity(conn);
                    }
                }
                conn->send(*frame.ws_payload);
                return conn->connected();
            },
            [conn] {
                if (conn) {
                    conn->shutdown(drogon::CloseCode::kNormalClosure, "outbound_overflow");
                }
            });
        outbound->setLimits(caps.max_outbound_messages, caps.max_outbound_bytes);
        if (tcp_conn) {
            outbound->attachConnection(tcp_conn, caps.max_outbound_bytes);
        }

        if (!hub.addSubscriber(client_id, RealtimeTransport::WebSocket, auth, {}, outbound)) {
            conn->shutdown(drogon::CloseCode::kViolation, "Connection limit reached");
            return;
        }

        std::lock_guard lock(m_mutex);
        m_sessions[conn] = std::move(session);
    }

    void MbWSMgr::removeConnection(const drogon::WebSocketConnectionPtr &conn) {
        std::string client_id;
        {
            std::lock_guard lock(m_mutex);
            if (auto it = m_sessions.find(conn); it != m_sessions.end()) {
                client_id = it->second.client_id;
                m_sessions.erase(it);
            }
        }
        if (!client_id.empty()) {
            m_app.router().sseMgr().hub().removeSubscriber(client_id);
        }
    }

    void MbWSMgr::setTopics(const drogon::WebSocketConnectionPtr &conn,
                          const std::vector<std::string> &topics) {
        std::string client_id;
        {
            std::lock_guard lock(m_mutex);
            if (auto it = m_sessions.find(conn); it != m_sessions.end()) {
                client_id = it->second.client_id;
            }
        }
        if (client_id.empty()) {
            return;
        }

        const auto access = m_app.router().sseMgr().hub().setSubscriberTopics(client_id, topics);
        std::lock_guard lock(m_mutex);
        if (auto it = m_sessions.find(conn); it != m_sessions.end()) {
            it->second.topics = {access.granted.begin(), access.granted.end()};
            touchWsSession(it->second);
        }
    }

    void MbWSMgr::unsubscribe(const drogon::WebSocketConnectionPtr &conn,
                             const std::vector<std::string> &topics) {
        std::vector<std::string> remaining;
        {
            std::lock_guard lock(m_mutex);
            auto it = m_sessions.find(conn);
            if (it == m_sessions.end()) {
                return;
            }
            auto next = it->second.topics;
            for (const auto &topic : topics) {
                next.erase(topic);
            }
            remaining.assign(next.begin(), next.end());
        }
        setTopics(conn, remaining);
    }

    void MbWSMgr::broadcastChange(const json &change_event) {
        m_app.router().sseMgr().hub().broadcastEntityChange(change_event);
    }

    size_t MbWSMgr::connectionCount() {
        std::lock_guard lock(m_mutex);
        return m_sessions.size();
    }

    std::optional<RealtimeWsSession> MbWSMgr::getSession(const drogon::WebSocketConnectionPtr &conn) {
        std::lock_guard lock(m_mutex);
        if (auto it = m_sessions.find(conn); it != m_sessions.end()) {
            return it->second;
        }
        return std::nullopt;
    }

    void MbWSMgr::updateSession(const drogon::WebSocketConnectionPtr &conn, const RealtimeWsSession &session) {
        std::lock_guard lock(m_mutex);
        if (auto it = m_sessions.find(conn); it != m_sessions.end()) {
            it->second = session;
        }
    }

    void MbWSMgr::updateActivity(const drogon::WebSocketConnectionPtr &conn) {
        std::lock_guard lock(m_mutex);
        if (auto it = m_sessions.find(conn); it != m_sessions.end()) {
            touchWsSession(it->second);
        }
    }

    void MbWSMgr::cleanupStaleConnections(const MantisBase &app,
                                        const std::chrono::steady_clock::time_point now) {
        struct StaleConn {
            drogon::WebSocketConnectionPtr conn;
            bool token_expired{false};
        };
        std::vector<StaleConn> stale;

        {
            std::lock_guard lock(m_mutex);
            for (auto &[conn, session] : m_sessions) {
                if (isAuthExpired(session.auth, app)) {
                    stale.push_back({conn, true});
                    continue;
                }

                const auto connected_seconds = std::chrono::duration_cast<std::chrono::seconds>(
                    now - session.connected_at).count();
                const auto idle_minutes = std::chrono::duration_cast<std::chrono::minutes>(
                    now - session.last_activity).count();

                if (session.topics.empty()) {
                    if (connected_seconds > kRealtimeNoTopicGraceSeconds) {
                        stale.push_back({conn, false});
                    }
                    continue;
                }

                if (idle_minutes > kRealtimeIdleTimeoutMinutes) {
                    stale.push_back({conn, false});
                }
            }
        }

        for (const auto &entry : stale) {
            if (entry.token_expired) {
                json err = {{"type", "error"}, {"message", "token_expired"}};
                entry.conn->send(err.dump());
                entry.conn->shutdown(drogon::CloseCode::kViolation, "token_expired");
            } else {
                entry.conn->shutdown(drogon::CloseCode::kNormalClosure, "idle_timeout");
            }
            removeConnection(entry.conn);
        }
    }

    namespace {

        RealtimeWsSession *wsSessionFromConn(const drogon::WebSocketConnectionPtr &conn) {
            if (auto ctx = conn->getContext<RealtimeWsSession>(); ctx) {
                return ctx.get();
            }
            return nullptr;
        }

        void syncConnContext(const drogon::WebSocketConnectionPtr &conn, const RealtimeWsSession &session) {
            conn->setContext(std::make_shared<RealtimeWsSession>(session));
        }

        RealtimeAuthSnapshot resolveWsMessageAuth(const MantisBase &app, const json &msg,
                                                    RealtimeWsSession *session) {
            if (msg.contains("token") && msg["token"].is_string()) {
                const auto token = trim(msg["token"].get<std::string>());
                if (!token.empty()) {
                    return resolveRealtimeAuth(app, token);
                }
            }
            return session ? session->auth : makeGuestAuthSnapshot();
        }

        void sendWsError(const drogon::WebSocketConnectionPtr &conn, const std::string &message) {
            json err = {{"type", "error"}, {"message", message}};
            conn->send(err.dump());
        }

        void handleSubscribe(const MantisBase &app,
                             const drogon::WebSocketConnectionPtr &conn,
                             const json &msg) {
            auto session_ctx = conn->getContext<RealtimeWsSession>();
            if (!session_ctx) {
                sendWsError(conn, "Session not initialized");
                return;
            }

            RealtimeWsSession session = *session_ctx;
            touchWsSession(session);

            const auto incoming_auth = resolveWsMessageAuth(app, msg, &session);
            auto session_auth = session.auth;
            const auto upgrade = tryUpgradeAuth(session_auth, incoming_auth);

            if (upgrade == MbAuthUpgradeResult::DeniedDowngrade ||
                upgrade == MbAuthUpgradeResult::DeniedSwitch) {
                sendWsError(conn, "Auth upgrade denied");
                return;
            }

            if (upgrade == MbAuthUpgradeResult::Applied) {
                session.auth = session_auth;
            }

            auto topics = msg.value("topics", std::vector<std::string>{});
            auto &hub = app.router().sseMgr().hub();
            if (topics.size() > hub.limits().max_topics_per_session) {
                sendWsError(conn, "Too many topics requested");
                return;
            }

            auto &wsMgr = app.router().sseMgr().wsMgr();
            if (upgrade == MbAuthUpgradeResult::Applied) {
                hub.setSubscriberAuth(session.client_id, session.auth);
            }

            const auto access = hub.setSubscriberTopics(session.client_id, topics);
            session.topics = {access.granted.begin(), access.granted.end()};
            if (auto mgr_session = wsMgr.getSession(conn); mgr_session) {
                session.connected_at = mgr_session->connected_at;
                session.last_activity = std::max(session.last_activity, mgr_session->last_activity);
                session.client_id = mgr_session->client_id;
                mgr_session->auth = session.auth;
                mgr_session->topics = session.topics;
                mgr_session->last_activity = session.last_activity;
                wsMgr.updateSession(conn, *mgr_session);
            }

            syncConnContext(conn, session);

            json ack = {
                {"type", "subscribed"},
                {"topics", access.granted},
                {"denied", access.denied}
            };
            conn->send(ack.dump());
        }

        json channelPayloadFromMessage(const json &msg) {
            if (msg.contains("data")) {
                return msg["data"];
            }
            return json::object();
        }

        void handleChannelCreate(const MantisBase &app,
                                 const drogon::WebSocketConnectionPtr &conn,
                                 const json &msg) {
            auto *session = wsSessionFromConn(conn);
            if (!session) {
                sendWsError(conn, "Session not initialized");
                return;
            }
            const auto result = app.router().sseMgr().hub().createChannel(session->auth, msg);
            if (!result.ok) {
                sendWsError(conn, result.error);
                return;
            }
            json ack = result.data;
            ack["type"] = "channel.created";
            conn->send(ack.dump());
        }

        void handleChannelPublish(const MantisBase &app,
                                  const drogon::WebSocketConnectionPtr &conn,
                                  const json &msg) {
            auto *session = wsSessionFromConn(conn);
            if (!session) {
                sendWsError(conn, "Session not initialized");
                return;
            }
            const auto topic = msg.value("topic", std::string{});
            const auto name = isChannelTopic(topic) ? channelNameFromTopic(topic) : topic;
            const auto result = app.router().sseMgr().hub().publishChannel(
                session->auth, name, channelPayloadFromMessage(msg));
            if (!result.ok) {
                sendWsError(conn, result.error);
                return;
            }
            json ack = result.data;
            ack["type"] = "channel.published";
            conn->send(ack.dump());
        }

        void handleChannelDelete(const MantisBase &app,
                                 const drogon::WebSocketConnectionPtr &conn,
                                 const json &msg) {
            auto *session = wsSessionFromConn(conn);
            if (!session) {
                sendWsError(conn, "Session not initialized");
                return;
            }
            const auto topic = msg.value("topic", std::string{});
            const auto name = isChannelTopic(topic) ? channelNameFromTopic(topic) : msg.value("name", std::string{});
            const auto result = app.router().sseMgr().hub().deleteChannel(session->auth, name);
            if (!result.ok) {
                sendWsError(conn, result.error);
                return;
            }
            json ack = result.data;
            ack["type"] = "channel.deleted";
            conn->send(ack.dump());
        }
    }

    void MbRealtimeWSController::handleNewConnection(
        const drogon::HttpRequestPtr &req,
        const drogon::WebSocketConnectionPtr &conn) {

        if (strToBool(getEnvOrDefault("MB_DISABLE_REALTIME_WS", "0"))) {
            conn->shutdown(drogon::CloseCode::kNormalClosure, "WebSocket is disabled");
            return;
        }

        auto &hub = m_app.router().sseMgr().hub();
        if (!hub.tryReserveWs()) {
            json err = {{"type", "error"}, {"message", "WebSocket connection limit reached"}};
            conn->send(err.dump());
            conn->shutdown(drogon::CloseCode::kViolation, "Connection limit reached");
            return;
        }

        RealtimeWsSession session;
        session.client_id = generateRealtimeClientId("rt_ws");
        session.auth = resolveRealtimeAuth(m_app, resolveRealtimeToken(req));
        session.connected_at = std::chrono::steady_clock::now();
        session.last_activity = session.connected_at;

        m_app.logger().info("WebSocket", std::format("WS connection {} from {}",
                       session.client_id, conn->peerAddr().toIpPort()));

        conn->setContext(std::make_shared<RealtimeWsSession>(session));

        auto &wsMgr = m_app.router().sseMgr().wsMgr();
        wsMgr.addConnection(conn, session, req->getConnectionPtr().lock());

        if (!hub.hasSubscriber(session.client_id)) {
            hub.releaseWsReservation();
            return;
        }

        json welcome = {
            {"type", "connected"},
            {"client_id", session.client_id},
            {"topics", json::array()}
        };
        conn->send(welcome.dump());
    }

    void MbRealtimeWSController::handleNewMessage(
        const drogon::WebSocketConnectionPtr &conn,
        std::string &&message,
        const drogon::WebSocketMessageType &type) {

        // Text messages and client-sent ping frames are activity. Pong frames
        // are not: Drogon pings every 30 seconds, so counting the automatic
        // replies would disable the idle timeout.
        if (type != drogon::WebSocketMessageType::Text && type != drogon::WebSocketMessageType::Ping)
            return;

        if (auto *session = wsSessionFromConn(conn); session) {
            touchWsSession(*session);
            m_app.router().sseMgr().wsMgr().updateActivity(conn);
        }

        if (type == drogon::WebSocketMessageType::Ping)
            return;

        try {
            auto msg = json::parse(message);
            auto msgType = msg.value("type", "");

            if (msgType == "subscribe" || msgType == "auth") {
                handleSubscribe(m_app, conn, msg);
            } else if (msgType == "unsubscribe") {
                auto topics = msg.value("topics", std::vector<std::string>{});
                if (!topics.empty()) {
                    auto &wsMgr = m_app.router().sseMgr().wsMgr();
                    wsMgr.unsubscribe(conn, topics);

                    json ack = {{"type", "unsubscribed"}, {"topics", topics}};
                    conn->send(ack.dump());
                }
            } else if (msgType == "ping") {
                json pong = {{"type", "pong"}};
                conn->send(pong.dump());
            } else if (msgType == "channel.create") {
                handleChannelCreate(m_app, conn, msg);
            } else if (msgType == "channel.publish") {
                handleChannelPublish(m_app, conn, msg);
            } else if (msgType == "channel.delete") {
                handleChannelDelete(m_app, conn, msg);
            }
        } catch (const std::exception &) {
            json err = {{"type", "error"}, {"message", "Invalid message format"}};
            conn->send(err.dump());
        }
    }

    void MbRealtimeWSController::handleConnectionClosed(
        const drogon::WebSocketConnectionPtr &conn) {

        m_app.logger().info("WebSocket", "WS connection closed");

        auto &wsMgr = m_app.router().sseMgr().wsMgr();
        wsMgr.removeConnection(conn);
    }

} // namespace mb
