#include <memory>
#include <sstream>
#include <utility>
#include <vector>

#include "../../include/mantisbase/core/sse.h"
#include "../../include/mantisbase/core/ws.h"
#include "../../include/mantisbase/core/realtime_hub.h"
#include "../../include/mantisbase/core/realtime_session.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/utils/utils.h"

#include <drogon/drogon.h>

namespace mb {
    namespace {

        std::vector<std::string> topicsJsonToStrings(const json &topics) {
            std::vector<std::string> result;
            for (const auto &topic : topics) {
                auto entity_name = topic["entity"].get<std::string>();
                auto record_id = topic["id"].get<std::string>();
                if (topic.contains("raw") && topic["raw"].is_string()) {
                    result.push_back(topic["raw"].get<std::string>());
                    continue;
                }
                if (!record_id.empty()) {
                    entity_name = std::format("{}:{}", entity_name, record_id);
                }
                result.push_back(entity_name);
            }
            return result;
        }

        std::set<std::string> vectorToTopicSet(const std::vector<std::string> &topics) {
            return {topics.begin(), topics.end()};
        }

        json topicSetToJsonArray(const std::set<std::string> &topics) {
            json arr = json::array();
            for (const auto &topic : topics) {
                arr.push_back(topic);
            }
            return arr;
        }

        std::string resolveSubscribeToken(MbRequest &req) {
            const auto &[body, err] = req.bodyAsJson();
            if (err.empty() && body.contains("token") && body["token"].is_string()) {
                const auto token = trim(body["token"].get<std::string>());
                if (!token.empty()) {
                    return token;
                }
            }

            return resolveRealtimeToken(req.drogonRequest());
        }

        drogon::HttpResponsePtr jsonErrorResponse(int status, const std::string &error) {
            auto resp = drogon::HttpResponse::newHttpResponse();
            resp->setStatusCode(static_cast<drogon::HttpStatusCode>(status));
            resp->setContentTypeString("application/json");
            json body = {{"status", status}, {"error", error}, {"data", json::object()}};
            resp->setBody(body.dump());
            return resp;
        }

        void sendJson(const MbResponse &res, int status, const std::string &error, const json &data = json::object()) {
            res.sendJSON(status, {
                {"status", status},
                {"error", error},
                {"data", data}
            });
        }

        RealtimeAuthSnapshot requestAuth(MbRequest &req) {
            return resolveRealtimeAuth(req.mbApp(), resolveRealtimeToken(req.drogonRequest()));
        }
    } // namespace

    MbSSEMgr::MbSSEMgr(const MantisBase &app)
        : MbAppMixin(app),
          m_wsMgr(std::make_unique<MbWSMgr>(app)),
          m_hub(std::make_unique<RealtimeHub>(app)) {
    }

    MbSSEMgr::~MbSSEMgr() { stop(); }

    void MbSSEMgr::createRoutes() {
        auto &router = mbApp().router();

        auto sseGetMiddlewares = std::make_shared<std::vector<MbMiddlewareFn>>(
            std::vector<MbMiddlewareFn>{validateSubTopics(false)});

        drogon::app().registerHandler(
            "/api/v1/realtime",
            [this, sseGetMiddlewares](const drogon::HttpRequestPtr &req,
                                      std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
                if (strToBool(getEnvOrDefault("MB_DISABLE_REALTIME_SSE", "0"))) {
                    callback(jsonErrorResponse(503, "SSE is disabled"));
                    return;
                }

                MbRequest ma_req{mbApp(), req};
                MbResponse ma_res{mbApp()};

                auto &preMiddlewares = mbApp().router().preRoutingMiddlewares();
                for (const auto &mw : preMiddlewares) {
                    if (mw(ma_req, ma_res) == MbHandlerResponse::Handled) {
                        callback(ma_res.drogonResponse());
                        return;
                    }
                }

                for (const auto &mw : *sseGetMiddlewares) {
                    if (mw(ma_req, ma_res) == MbHandlerResponse::Handled) {
                        callback(ma_res.drogonResponse());
                        return;
                    }
                }

                const auto caps = m_hub->limits();
                const auto requested_topics = topicsJsonToStrings(ma_req.get<json>("topics", json::array()));
                if (requested_topics.size() > caps.max_topics_per_session) {
                    callback(jsonErrorResponse(400, "Too many topics requested"));
                    return;
                }

                if (!m_hub->tryReserveSse()) {
                    callback(jsonErrorResponse(503, "SSE connection limit reached"));
                    return;
                }

                const auto auth_snap = resolveRealtimeAuth(mbApp(), resolveRealtimeToken(req));
                const auto access = m_hub->filterTopics(requested_topics, auth_snap);
                const auto granted_topics = vectorToTopicSet(access.granted);
                auto tcp_conn = req->getConnectionPtr().lock();

                auto resp = drogon::HttpResponse::newAsyncStreamResponse(
                    [this, granted_topics, auth_snap, denied = access.denied, tcp_conn](drogon::ResponseStreamPtr stream) {
                        const auto client_id = createSession(granted_topics, std::move(stream), auth_snap, tcp_conn);

                        if (client_id.empty()) {
                            m_hub->releaseSseReservation();
                            if (stream) {
                                stream->close();
                            }
                            return;
                        }

                        if (auto session = getSession(client_id); session) {
                            json connected = {
                                {"client_id", client_id},
                                {"topics", topicSetToJsonArray(granted_topics)},
                                {"timestamp", std::chrono::system_clock::to_time_t(std::chrono::system_clock::now())}
                            };
                            if (!denied.empty()) {
                                connected["denied"] = denied;
                            }
                            session->sendEvent("connected", connected);
                        }
                    });

                resp->setContentTypeString("text/event-stream");
                resp->addHeader("Cache-Control", "no-cache");
                resp->addHeader("Connection", "keep-alive");
                resp->addHeader("X-Accel-Buffering", "no");
                mbApp().router().applyCorsHeaders(req, resp);
                callback(resp);
            },
            {drogon::Get});

        router.Post("/api/v1/realtime",
                    handleSSESessionUpdate(),
                    {validateSubTopics(true)});

        router.Get("/api/v1/realtime/channels", [](MbRequest &req, MbResponse &res) {
            const auto result = req.mbApp().router().sseMgr().hub().listChannels(requestAuth(req));
            sendJson(res, result.status, result.ok ? "" : result.error, result.ok ? result.data : json::object());
        });

        router.Post("/api/v1/realtime/channels", [](MbRequest &req, MbResponse &res) {
            const auto &[body, err] = req.bodyAsJson();
            if (!err.empty()) {
                sendJson(res, 400, err);
                return;
            }
            const auto result = req.mbApp().router().sseMgr().hub().createChannel(requestAuth(req), body);
            sendJson(res, result.status, result.ok ? "" : result.error, result.ok ? result.data : json::object());
        });

        router.Post("/api/v1/realtime/channels/:name", [](MbRequest &req, MbResponse &res) {
            const auto &[body, err] = req.bodyAsJson();
            if (!err.empty()) {
                sendJson(res, 400, err);
                return;
            }
            json payload = json::object();
            if (body.contains("data")) {
                payload = body["data"];
            } else if (body.is_object()) {
                payload = body;
            }
            const auto result = req.mbApp().router().sseMgr().hub().publishChannel(
                requestAuth(req), req.pathParamValue("name"), payload);
            sendJson(res, result.status, result.ok ? "" : result.error, result.ok ? result.data : json::object());
        });

        router.Delete("/api/v1/realtime/channels/:name", [](MbRequest &req, MbResponse &res) {
            const auto result = req.mbApp().router().sseMgr().hub().deleteChannel(
                requestAuth(req), req.pathParamValue("name"));
            sendJson(res, result.status, result.ok ? "" : result.error, result.ok ? result.data : json::object());
        });

        MbRealtimeWSController::initPathRouting();
        drogon::app().registerController(std::make_shared<MbRealtimeWSController>(mbApp()));
    }

    std::string MbSSEMgr::createSession(const std::set<std::string> &initial_topics,
                                      drogon::ResponseStreamPtr stream,
                                      RealtimeAuthSnapshot auth,
                                      trantor::TcpConnectionPtr conn) {
        const auto client_id = generateRealtimeClientId("rt_sse");
        auto session = std::make_shared<MbSSESession>(client_id, initial_topics, std::move(stream), auth);
        const auto caps = m_hub->limits();

        auto outbound = std::make_shared<RealtimeOutbound>(
            RealtimeTransport::Sse,
            [session](const RealtimeFrame &frame) {
                if (!frame.sse_payload) {
                    return false;
                }
                std::string wire = "event: " + frame.sse_event + "\n";
                wire += "data: " + *frame.sse_payload + "\n\n";
                return session->sendRaw(wire);
            },
            [session] { session->close(); });
        outbound->setLimits(caps.max_outbound_messages, caps.max_outbound_bytes);
        if (conn) {
            outbound->attachConnection(conn, caps.max_outbound_bytes);
        }

        if (conn) {
            session->attachConnection(conn);
        }

        if (!m_hub->addSubscriber(client_id, RealtimeTransport::Sse, auth, initial_topics, outbound)) {
            session->close();
            return "";
        }

        {
            std::lock_guard lock(m_sessions_mutex);
            m_sessions[client_id] = session;
        }

        logger().info("SSE Manager",
                      std::format("New SSE session: {} (Total: {})", client_id, getSessionCount()));

        return client_id;
    }

    std::shared_ptr<MbSSESession> MbSSEMgr::fetchSession(const std::string &client_id) {
        std::lock_guard<std::mutex> lock(m_sessions_mutex);
        if (const auto it = m_sessions.find(client_id); it != m_sessions.end()) {
            return it->second;
        }

        throw MbException(404, "Session not found!");
    }

    void MbSSEMgr::removeSession(const std::string &client_id) {
        std::shared_ptr<MbSSESession> session;
        {
            std::lock_guard<std::mutex> lock(m_sessions_mutex);
            if (const auto it = m_sessions.find(client_id); it != m_sessions.end()) {
                session = it->second;
                m_sessions.erase(it);
            }
        }

        if (session) {
            session->close();
            logger().info("SSE Manager",
                          std::format("Removed SSE session: {} (Remaining: {})",
                                      client_id, getSessionCount()));
        }
        m_hub->removeSubscriber(client_id);
    }

    void MbSSEMgr::updateActivity(const std::string &client_id) {
        std::lock_guard<std::mutex> lock(m_sessions_mutex);
        if (const auto it = m_sessions.find(client_id); it != m_sessions.end()) {
            it->second->updateActivity();
        }
    }

    std::shared_ptr<MbSSESession> MbSSEMgr::getSession(const std::string &client_id) {
        std::lock_guard<std::mutex> lock(m_sessions_mutex);

        if (const auto it = m_sessions.find(client_id); it != m_sessions.end()) {
            return it->second;
        }
        return nullptr;
    }

    void MbSSEMgr::broadcastChange(const json &change_event) {
        try {
            m_hub->broadcastEntityChange(change_event);
        } catch (const std::exception &e) {
            logger().info("SSE Manager", "Broadcasting message failed!", e.what());
        }
    }

    size_t MbSSEMgr::getSessionCount() {
        std::lock_guard lock(m_sessions_mutex);
        return m_sessions.size();
    }

    MbWSMgr &MbSSEMgr::wsMgr() const {
        return *m_wsMgr;
    }

    RealtimeHub &MbSSEMgr::hub() const {
        return *m_hub;
    }

    void MbSSEMgr::start() {
        mbApp().rt().runWorker([this](const json &items) {
            for (const auto &data_item : items) broadcastChange(data_item);
        });

        m_cleanup_thread = std::thread([this] {
            int ticks = 0;
            while (m_running.load()) {
                {
                    std::unique_lock lock(m_sessions_mutex);
                    m_cv.wait_for(lock, std::chrono::seconds(1));
                }
                if (!m_running.load()) {
                    break;
                }
                ++ticks;
                if (ticks >= kRealtimeCleanupIntervalSeconds) {
                    ticks = 0;
                    cleanupIdleSessions();
                } else {
                    reapDisconnectedSessions();
                }
            }
        });
    }

    void MbSSEMgr::stop() {
        mbApp().rt().stopWorker();

        m_running.store(false);
        m_cv.notify_all();

        if (m_cleanup_thread.joinable()) {
            m_cleanup_thread.join();
        }
    }

    bool MbSSEMgr::isRunning() const { return m_running.load(); }

    std::function<void(MbRequest &, MbResponse &)> MbSSEMgr::handleSSESessionUpdate() {
        return [](MbRequest &req, MbResponse &res) {
            const auto topics = req.get<json>("topics", json::array());
            const auto client_id = req.get<std::string>("client_id", std::string{});

            auto &sse_mgr = req.mbApp().router().sseMgr();
            const auto caps = sse_mgr.hub().limits();

            const auto requested_topics = topicsJsonToStrings(topics);
            if (requested_topics.size() > caps.max_topics_per_session) {
                sendJson(res, 400, "Too many topics requested");
                return;
            }

            const auto session = sse_mgr.getSession(client_id);
            if (!session) {
                sendJson(res, 404, "Client session not found");
                return;
            }

            const auto incoming_auth = resolveRealtimeAuth(req.mbApp(), resolveSubscribeToken(req));
            auto session_auth = session->authSnapshot();
            const auto upgrade = tryUpgradeAuth(session_auth, incoming_auth);

            if (upgrade == MbAuthUpgradeResult::DeniedDowngrade) {
                sendJson(res, 403, "Cannot downgrade authenticated realtime session to guest");
                return;
            }

            if (upgrade == MbAuthUpgradeResult::DeniedSwitch) {
                sendJson(res, 403, "Cannot switch authenticated user on an existing realtime session");
                return;
            }

            if (upgrade == MbAuthUpgradeResult::Applied) {
                session->setAuthSnapshot(session_auth);
                sse_mgr.hub().setSubscriberAuth(client_id, session_auth);
            }

            const auto access = sse_mgr.hub().setSubscriberTopics(client_id, requested_topics);
            const auto granted_topics = vectorToTopicSet(access.granted);
            session->setTopics(granted_topics);

            sendJson(res, 200, "", {
                {"client_id", client_id},
                {"topics", topicSetToJsonArray(granted_topics)},
                {"denied", access.denied}
            });
        };
    }

    std::function<mb::MbHandlerResponse(MbRequest &, MbResponse &)> MbSSEMgr::validateSubTopics(
        bool is_updating) {
        return [is_updating](MbRequest &req, const MbResponse &res) {
            try {
                std::set<std::string> topics;
                if (is_updating) {
                    const auto &[body, err] = req.bodyAsJson();

                    if (!err.empty()) {
                        sendJson(res, 400, err);
                        return MbHandlerResponse::Handled;
                    }

                    if (!body.contains("client_id")) {
                        sendJson(res, 400, "Missing client_id in request body.");
                        return MbHandlerResponse::Handled;
                    }

                    const std::string client_id = body["client_id"];
                    if (client_id.empty()) {
                        sendJson(res, 400, "Invalid client_id provided");
                        return MbHandlerResponse::Handled;
                    }

                    if (!body.contains("topics")) {
                        sendJson(res, 400, "Missing topics array in request body.");
                        return MbHandlerResponse::Handled;
                    }

                    if (!body["topics"].is_array()) {
                        sendJson(res, 400, std::format(
                            "Expected topics array in request body but found `{}`.",
                            body["topics"].dump()));
                        return MbHandlerResponse::Handled;
                    }

                    for (const auto &sub : body["topics"]) {
                        if (auto topic = trim(sub.get<std::string>()); !topic.empty()) {
                            topics.insert(topic);
                        }
                    }

                    req.set("client_id", client_id);
                } else if (req.hasQueryParam("topics")) {
                    const std::string topics_param = req.queryParamValue("topics");
                    std::istringstream ss(topics_param);
                    std::string topic;

                    while (std::getline(ss, topic, ',')) {
                        topic = trim(topic);
                        if (!topic.empty()) {
                            topics.insert(topic);
                        }
                    }
                }

                json parsed_topics = json::array();
                const auto caps = req.mbApp().router().sseMgr().hub().limits();
                for (const auto &topic : topics) {
                    if (isChannelTopic(topic)) {
                        const auto name = channelNameFromTopic(topic);
                        if (!isValidChannelName(name, caps.max_channel_name_length)) {
                            sendJson(res, 400, "Invalid topic name, expected valid channel name.");
                            return MbHandlerResponse::Handled;
                        }
                        parsed_topics.push_back({
                            {"entity", "ch"},
                            {"id", name},
                            {"raw", topic}
                        });
                        continue;
                    }

                    const auto array = splitString(topic, ":");
                    const auto entity_name = array.at(0);
                    const auto record_id = array.size() > 1 && array.at(1) != "*" ? array.at(1) : "";

                    if (!req.mbApp().hasEntity(entity_name)) {
                        sendJson(res, 400, "Invalid topic name, expected valid entity name.");
                        return MbHandlerResponse::Handled;
                    }

                    parsed_topics.push_back({
                        {"entity", entity_name},
                        {"id", record_id}
                    });
                }

                req.set("topics", parsed_topics);
            } catch (std::exception &e) {
                std::cerr << e.what() << std::endl;
                sendJson(res, 500, "An internal error occurred.");
                return MbHandlerResponse::Handled;
            }

            return MbHandlerResponse::Unhandled;
        };
    }

    void MbSSEMgr::reapDisconnectedSessions() {
        std::vector<std::string> stale;
        {
            std::lock_guard lock(m_sessions_mutex);
            for (auto &[sessionId, session] : m_sessions) {
                if (!session->isActive() || session->connectionClosed() ||
                    (m_hub->outbound(sessionId) && m_hub->outbound(sessionId)->dropped())) {
                    stale.push_back(sessionId);
                }
            }
        }
        for (const auto &sessionId : stale) {
            removeSession(sessionId);
        }
    }

    void MbSSEMgr::cleanupIdleSessions() {
        const auto now = std::chrono::steady_clock::now();
        std::vector<std::pair<std::string, std::shared_ptr<MbSSESession>>> snapshot;
        std::vector<std::string> stale_sessions;

        {
            std::lock_guard lock(m_sessions_mutex);
            for (auto &[sessionId, session] : m_sessions) {
                snapshot.emplace_back(sessionId, session);
            }
        }

        std::vector<std::pair<std::shared_ptr<MbSSESession>, json>> pings;
        for (auto &[sessionId, session] : snapshot) {
            if (!session->isActive() || session->connectionClosed() ||
                (m_hub->outbound(sessionId) && m_hub->outbound(sessionId)->dropped())) {
                stale_sessions.push_back(sessionId);
                continue;
            }

            if (isAuthExpired(session->authSnapshot(), mbApp())) {
                session->sendEvent("error", {{"reason", "token_expired"}});
                stale_sessions.push_back(sessionId);
                continue;
            }

            const auto connected_seconds = std::chrono::duration_cast<std::chrono::seconds>(
                now - session->getConnectedAt()).count();
            const auto idle_minutes = std::chrono::duration_cast<std::chrono::minutes>(
                now - session->getLastActivity()).count();

            if (session->getTopics().empty()) {
                if (connected_seconds > kRealtimeNoTopicGraceSeconds) {
                    stale_sessions.push_back(sessionId);
                }
                continue;
            }

            if (idle_minutes > kRealtimeIdleTimeoutMinutes) {
                stale_sessions.push_back(sessionId);
                continue;
            }

            pings.emplace_back(session, json{{"type", "keepalive"}});
        }

        for (const auto &[session, payload] : pings) {
            session->sendEvent("ping", payload);
        }

        for (const auto &sessionId : stale_sessions) {
            logger().warn("SSE Manager", std::format("Removing stale session: {}", sessionId));
            removeSession(sessionId);
        }

        if (!stale_sessions.empty()) {
            logger().info("SSE Manager",
                          std::format("Cleaned up {} stale sessions (Active: {})",
                                      stale_sessions.size(), getSessionCount()));
        }

        if (m_wsMgr) {
            m_wsMgr->cleanupStaleConnections(mbApp(), now);
        }
    }
}
