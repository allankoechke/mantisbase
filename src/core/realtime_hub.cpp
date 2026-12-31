#include "../../include/mantisbase/core/realtime_hub.h"

#include "../../include/mantisbase/core/http.h"
#include "../../include/mantisbase/core/models/access_rules.h"
#include "../../include/mantisbase/core/models/entity.h"
#include "../../include/mantisbase/core/realtime_session.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/utils/utils.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ranges>

namespace mb {
    namespace {
        thread_local MbRequest *t_script_request = nullptr;

        json stringOpt(const json &opts, const char *key) {
            if (!opts.is_object() || !opts.contains(key) || !opts[key].is_string()) {
                return nullptr;
            }
            return opts[key];
        }

        RealtimeAuthSnapshot makeInProcessAuth(const MantisBase &app, const std::string &entity_name,
                                               const std::string &id) {
            RealtimeAuthSnapshot snap = makeGuestAuthSnapshot();
            snap.auth["type"] = entity_name == "mb_admins" ? "admin" : "user";
            snap.auth["mode"] = "inprocess";
            snap.auth["auth_method"] = "inprocess";
            snap.auth["entity"] = entity_name;
            snap.auth["id"] = id;
            snap.auth["user"] = json{{"id", id}};
            if (!entity_name.empty() && !id.empty() && app.hasEntity(entity_name)) {
                try {
                    const auto entity = app.entity(entity_name);
                    if (auto user = entity.read(id); user.has_value()) {
                        auto record = *user;
                        entity.omitHiddenFields(record);
                        snap.auth["user"] = std::move(record);
                    }
                } catch (...) {
                }
            }
            snap.verification = {
                {"verified", true},
                {"claims", {{"id", id}, {"entity", entity_name}}},
                {"error", ""}
            };
            return snap;
        }

        size_t jsonSize(const json &configs, const char *key, size_t fallback) {
            if (!configs.contains(key) || !configs[key].is_number_integer()) {
                return fallback;
            }
            const auto value = configs[key].get<std::int64_t>();
            return value > 0 ? static_cast<size_t>(value) : fallback;
        }

        void redactChangeEvent(const MantisBase &app, json &event) {
            if (!event.is_object()) {
                return;
            }

            const auto entity_name = event.value("entity", std::string{});
            const bool known = !entity_name.empty() && app.hasEntity(entity_name);

            auto strip = [&](const char *key) {
                if (!event.contains(key) || !event[key].is_object()) {
                    return;
                }
                if (known) {
                    auto entity = app.entity(entity_name);
                    entity.redactSensitiveFields(event[key]);
                } else {
                    event[key].erase("password");
                }
            };
            strip("new_data");
            strip("old_data");
        }

        json deniedEntry(const std::string &topic, const std::string &reason, int status) {
            return {{"topic", topic}, {"reason", reason}, {"status", status}};
        }

        bool isAdminSnapshot(const RealtimeAuthSnapshot &snap) {
            return isAuthenticatedSnapshot(snap) && isAdminAuth(snap.auth);
        }

        std::string ownerKey(const std::string &entity, const std::string &id) {
            return entity + ":" + id;
        }
    } // namespace

    RealtimeLimits realtimeLimitsFromSettings(const json &configs) {
        RealtimeLimits limits;
        limits.max_sse_connections = jsonSize(configs, "realtimeMaxSseConnections", limits.max_sse_connections);
        limits.max_ws_connections = jsonSize(configs, "realtimeMaxWsConnections", limits.max_ws_connections);
        limits.max_topics_per_session = jsonSize(configs, "realtimeMaxTopicsPerSession", limits.max_topics_per_session);
        limits.max_outbound_messages = jsonSize(configs, "realtimeMaxOutboundMessages", limits.max_outbound_messages);
        limits.max_outbound_bytes = jsonSize(configs, "realtimeMaxOutboundBytes", limits.max_outbound_bytes);
        limits.max_channel_name_length = jsonSize(configs, "realtimeMaxChannelNameLength", limits.max_channel_name_length);
        limits.max_channel_payload_bytes = jsonSize(configs, "realtimeMaxChannelPayloadBytes", limits.max_channel_payload_bytes);
        limits.max_channels = jsonSize(configs, "realtimeMaxChannels", limits.max_channels);
        limits.max_channel_subscribers = jsonSize(configs, "realtimeMaxChannelSubscribers", limits.max_channel_subscribers);
        return limits;
    }

    bool isChannelTopic(const std::string &topic) {
        return topic.starts_with("ch:");
    }

    std::string channelNameFromTopic(const std::string &topic) {
        if (!isChannelTopic(topic) || topic.size() <= 3) {
            return {};
        }
        return topic.substr(3);
    }

    std::string channelTopicForName(const std::string &name) {
        return "ch:" + name;
    }

    bool isValidChannelName(const std::string &name, const size_t max_length) {
        if (name.empty() || name.size() > max_length) {
            return false;
        }
        return std::ranges::all_of(name, [](const unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '-';
        });
    }

    bool isValidChannelAcl(const std::string &mode) {
        return mode == "public" || mode == "auth" || mode == "owner";
    }

    bool channelAclAllows(const std::string &mode,
                          const RealtimeAuthSnapshot &snap,
                          const std::string &owner_entity,
                          const std::string &owner_id) {
        if (mode == "public") {
            return true;
        }
        if (mode == "auth") {
            return isAuthenticatedSnapshot(snap);
        }
        if (mode == "owner") {
            if (isAdminSnapshot(snap)) {
                return true;
            }
            const auto [entity, id] = realtimeAuthIdentity(snap);
            return !entity.empty() && entity == owner_entity && id == owner_id;
        }
        return false;
    }

    void RealtimeTopicIndex::add(const std::string &client_id, const std::set<std::string> &topics) {
        for (const auto &topic : topics) {
            m_topicSubs[topic].insert(client_id);
        }
    }

    void RealtimeTopicIndex::remove(const std::string &client_id, const std::set<std::string> &topics) {
        for (const auto &topic : topics) {
            if (auto it = m_topicSubs.find(topic); it != m_topicSubs.end()) {
                it->second.erase(client_id);
                if (it->second.empty()) {
                    m_topicSubs.erase(it);
                }
            }
        }
    }

    void RealtimeTopicIndex::replace(const std::string &client_id,
                                     const std::set<std::string> &old_topics,
                                     const std::set<std::string> &new_topics) {
        remove(client_id, old_topics);
        add(client_id, new_topics);
    }

    void RealtimeTopicIndex::eraseClient(const std::string &client_id, const std::set<std::string> &topics) {
        remove(client_id, topics);
    }

    void RealtimeTopicIndex::eraseTopic(const std::string &topic) {
        m_topicSubs.erase(topic);
    }

    std::vector<std::string> RealtimeTopicIndex::lookup(const std::string &topic) const {
        std::vector<std::string> ids;
        if (auto it = m_topicSubs.find(topic); it != m_topicSubs.end()) {
            ids.assign(it->second.begin(), it->second.end());
        }
        return ids;
    }

    std::vector<std::string> RealtimeTopicIndex::lookupUnion(const std::vector<std::string> &topics) const {
        std::unordered_set<std::string> seen;
        std::vector<std::string> ids;
        for (const auto &topic : topics) {
            if (auto it = m_topicSubs.find(topic); it != m_topicSubs.end()) {
                for (const auto &id : it->second) {
                    if (seen.insert(id).second) {
                        ids.push_back(id);
                    }
                }
            }
        }
        return ids;
    }

    size_t RealtimeTopicIndex::subscriberCount(const std::string &topic) const {
        if (auto it = m_topicSubs.find(topic); it != m_topicSubs.end()) {
            return it->second.size();
        }
        return 0;
    }

    bool RealtimeTopicIndex::contains(const std::string &topic, const std::string &client_id) const {
        if (auto it = m_topicSubs.find(topic); it != m_topicSubs.end()) {
            return it->second.contains(client_id);
        }
        return false;
    }

    size_t RealtimeTopicIndex::topicCount() const {
        return m_topicSubs.size();
    }

    RealtimeOutbound::RealtimeOutbound(RealtimeTransport transport, SendFn send, CloseFn close)
        : m_transport(transport), m_send(std::move(send)), m_close(std::move(close)) {}

    void RealtimeOutbound::attachConnection(const trantor::TcpConnectionPtr &conn, const size_t high_water_bytes) {
        if (!conn) {
            return;
        }
        m_loop = conn->getLoop();
        auto weak = weak_from_this();
        conn->setHighWaterMarkCallback(
            [weak](const trantor::TcpConnectionPtr &, size_t) {
                auto self = weak.lock();
                if (!self) {
                    return;
                }
                {
                    std::lock_guard lock(self->m_mutex);
                    self->m_paused = true;
                }
                if (self->m_loop) {
                    self->m_loop->runAfter(0.02, [weak] {
                        if (auto resumed = weak.lock()) {
                            {
                                std::lock_guard lock(resumed->m_mutex);
                                resumed->m_paused = false;
                            }
                            resumed->drainNow();
                        }
                    });
                }
            },
            high_water_bytes);
    }

    void RealtimeOutbound::setLimits(const size_t max_messages, const size_t max_bytes) {
        std::lock_guard lock(m_mutex);
        m_max_messages = max_messages;
        m_max_bytes = max_bytes;
    }

    size_t RealtimeOutbound::frameBytes(const RealtimeFrame &frame) const {
        if (m_transport == RealtimeTransport::Sse) {
            return (frame.sse_payload ? frame.sse_payload->size() : 0) + frame.sse_event.size() + 16;
        }
        return frame.ws_payload ? frame.ws_payload->size() : 0;
    }

    bool RealtimeOutbound::enqueue(RealtimeFrame frame) {
        if (m_dropped.load()) {
            return false;
        }

        bool overflow = false;
        {
            std::lock_guard lock(m_mutex);
            if (m_dropped.load()) {
                return false;
            }
            const auto bytes = frameBytes(frame);
            if (m_queue.size() + 1 > m_max_messages || m_queued_bytes + bytes > m_max_bytes) {
                overflow = true;
            } else {
                m_queued_bytes += bytes;
                m_queue.push_back(std::move(frame));
            }
        }

        if (overflow) {
            markDropped();
            if (m_close) {
                m_close();
            }
            return false;
        }

        scheduleDrain();
        return true;
    }

    void RealtimeOutbound::scheduleDrain() {
        {
            std::lock_guard lock(m_mutex);
            if (m_drain_scheduled || m_dropped.load()) {
                return;
            }
            m_drain_scheduled = true;
        }

        if (m_manual_drain) {
            std::lock_guard lock(m_mutex);
            m_drain_scheduled = false;
            return;
        }

        if (m_loop) {
            auto self = shared_from_this();
            m_loop->queueInLoop([self] { self->drainNow(); });
        } else {
            drainNow();
        }
    }

    void RealtimeOutbound::setManualDrain(const bool manual) {
        std::lock_guard lock(m_mutex);
        m_manual_drain = manual;
    }

    void RealtimeOutbound::drainNow() {
        std::unique_lock lock(m_mutex);
        m_drain_scheduled = false;
        drainLocked();
    }

    void RealtimeOutbound::drainLocked() {
        if (m_dropped.load()) {
            m_queue.clear();
            m_queued_bytes = 0;
            return;
        }

        while (!m_queue.empty() && !m_paused) {
            auto frame = std::move(m_queue.front());
            m_queue.pop_front();
            const auto bytes = frameBytes(frame);
            if (m_queued_bytes >= bytes) {
                m_queued_bytes -= bytes;
            } else {
                m_queued_bytes = 0;
            }

            m_mutex.unlock();
            const bool ok = m_send ? m_send(frame) : false;
            m_mutex.lock();

            if (!ok) {
                m_queue.clear();
                m_queued_bytes = 0;
                m_mutex.unlock();
                markDropped();
                if (m_close) {
                    m_close();
                }
                m_mutex.lock();
                return;
            }
        }
    }

    void RealtimeOutbound::markDropped() {
        m_dropped.store(true);
        std::lock_guard lock(m_mutex);
        m_queue.clear();
        m_queued_bytes = 0;
    }

    bool RealtimeOutbound::dropped() const {
        return m_dropped.load();
    }

    size_t RealtimeOutbound::queuedMessages() const {
        std::lock_guard lock(m_mutex);
        return m_queue.size();
    }

    size_t RealtimeOutbound::queuedBytes() const {
        std::lock_guard lock(m_mutex);
        return m_queued_bytes;
    }

    RealtimeHub::RealtimeHub(const MantisBase &app) : m_app(app) {}

    RealtimeLimits RealtimeHub::limits() const {
        return realtimeLimitsFromSettings(m_app.settings().configs());
    }

    bool RealtimeHub::tryReserveSse() {
        const auto caps = limits();
        std::lock_guard lock(m_mutex);
        if (m_sse_count + m_sse_reserved >= caps.max_sse_connections) {
            return false;
        }
        ++m_sse_reserved;
        return true;
    }

    void RealtimeHub::releaseSseReservation() {
        std::lock_guard lock(m_mutex);
        if (m_sse_reserved > 0) {
            --m_sse_reserved;
        }
    }

    bool RealtimeHub::tryReserveWs() {
        const auto caps = limits();
        std::lock_guard lock(m_mutex);
        if (m_ws_count + m_ws_reserved >= caps.max_ws_connections) {
            return false;
        }
        ++m_ws_reserved;
        return true;
    }

    void RealtimeHub::releaseWsReservation() {
        std::lock_guard lock(m_mutex);
        if (m_ws_reserved > 0) {
            --m_ws_reserved;
        }
    }

    void RealtimeHub::indexTopicsLocked(const std::string &client_id, const std::set<std::string> &topics) {
        m_index.add(client_id, topics);
    }

    void RealtimeHub::unindexTopicsLocked(const std::string &client_id, const std::set<std::string> &topics) {
        m_index.remove(client_id, topics);
    }

    bool RealtimeHub::addSubscriber(const std::string &client_id,
                                    const RealtimeTransport transport,
                                    RealtimeAuthSnapshot auth,
                                    const std::set<std::string> &topics,
                                    std::shared_ptr<RealtimeOutbound> outbound) {
        const auto caps = limits();
        if (outbound) {
            outbound->setLimits(caps.max_outbound_messages, caps.max_outbound_bytes);
        }

        std::lock_guard lock(m_mutex);
        if (m_subscribers.contains(client_id)) {
            return false;
        }

        if (transport == RealtimeTransport::Sse) {
            if (m_sse_reserved > 0) {
                --m_sse_reserved;
            }
            ++m_sse_count;
        } else {
            if (m_ws_reserved > 0) {
                --m_ws_reserved;
            }
            ++m_ws_count;
        }

        Subscriber sub;
        sub.client_id = client_id;
        sub.transport = transport;
        sub.auth = std::move(auth);
        sub.topics = topics;
        sub.outbound = std::move(outbound);
        m_subscribers.emplace(client_id, std::move(sub));
        indexTopicsLocked(client_id, topics);
        return true;
    }

    bool RealtimeHub::ownerHasSessionLocked(const std::string &owner_entity, const std::string &owner_id) const {
        if (owner_entity.empty() || owner_id.empty()) {
            return false;
        }
        for (const auto &[id, sub] : m_subscribers) {
            const auto [entity, ident] = realtimeAuthIdentity(sub.auth);
            if (entity == owner_entity && ident == owner_id) {
                return true;
            }
        }
        return false;
    }

    void RealtimeHub::dropChannelLocked(const std::string &name) {
        m_index.eraseTopic(channelTopicForName(name));
        m_channels.erase(name);
    }

    RealtimeFrame RealtimeHub::makeChannelClosedFrame(const std::string &name, const std::string &reason) const {
        json payload = {
            {"topic", channelTopicForName(name)},
            {"reason", reason}
        };
        json ws = payload;
        ws["type"] = "channel.closed";

        RealtimeFrame frame;
        frame.sse_event = "closed";
        frame.sse_payload = std::make_shared<const std::string>(payload.dump());
        frame.ws_payload = std::make_shared<const std::string>(ws.dump());
        return frame;
    }

    RealtimeFrame RealtimeHub::makeChannelMessageFrame(const std::string &name, const json &payload) const {
        json body = {
            {"topic", channelTopicForName(name)},
            {"timestamp", std::chrono::system_clock::to_time_t(std::chrono::system_clock::now())},
            {"data", payload}
        };
        json ws = body;
        ws["type"] = "channel.message";

        RealtimeFrame frame;
        frame.sse_event = "message";
        frame.sse_payload = std::make_shared<const std::string>(body.dump());
        frame.ws_payload = std::make_shared<const std::string>(ws.dump());
        return frame;
    }

    void RealtimeHub::collectChannelFramesLocked(
        const std::string &name,
        const RealtimeFrame &frame,
        std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> &out) {
        for (const auto &client_id : m_index.lookup(channelTopicForName(name))) {
            if (auto it = m_subscribers.find(client_id); it != m_subscribers.end() && it->second.outbound) {
                out.emplace_back(it->second.outbound, frame);
            }
        }
    }

    void RealtimeHub::closeOwnedChannelsLocked(const std::string &owner_entity,
                                               const std::string &owner_id,
                                               const std::string &reason,
                                               std::vector<std::pair<std::string, RealtimeFrame>> &pending) {
        if (owner_entity.empty() || owner_id.empty() || ownerHasSessionLocked(owner_entity, owner_id)) {
            return;
        }

        std::vector<std::string> closing;
        for (const auto &[name, channel] : m_channels) {
            if (channel.owner_entity == owner_entity && channel.owner_id == owner_id) {
                closing.push_back(name);
            }
        }

        for (const auto &name : closing) {
            pending.emplace_back(name, makeChannelClosedFrame(name, reason));
        }
    }

    void RealtimeHub::deliver(
        const std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> &batch) {
        std::vector<std::string> dropped;
        for (const auto &[outbound, frame] : batch) {
            if (!outbound) {
                continue;
            }
            outbound->enqueue(frame);
        }

        std::lock_guard lock(m_mutex);
        for (auto it = m_subscribers.begin(); it != m_subscribers.end();) {
            if (it->second.outbound && it->second.outbound->dropped()) {
                dropped.push_back(it->first);
                unindexTopicsLocked(it->first, it->second.topics);
                if (it->second.transport == RealtimeTransport::Sse) {
                    if (m_sse_count > 0) --m_sse_count;
                } else if (m_ws_count > 0) {
                    --m_ws_count;
                }
                it = m_subscribers.erase(it);
            } else {
                ++it;
            }
        }
    }

    void RealtimeHub::removeSubscriber(const std::string &client_id) {
        std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> batch;
        {
            std::lock_guard lock(m_mutex);
            auto it = m_subscribers.find(client_id);
            if (it == m_subscribers.end()) {
                return;
            }

            const auto [owner_entity, owner_id] = realtimeAuthIdentity(it->second.auth);
            unindexTopicsLocked(client_id, it->second.topics);
            if (it->second.transport == RealtimeTransport::Sse) {
                if (m_sse_count > 0) --m_sse_count;
            } else if (m_ws_count > 0) {
                --m_ws_count;
            }
            m_subscribers.erase(it);

            std::vector<std::pair<std::string, RealtimeFrame>> pending;
            closeOwnedChannelsLocked(owner_entity, owner_id, "owner_disconnected", pending);
            for (const auto &[name, frame] : pending) {
                collectChannelFramesLocked(name, frame, batch);
                dropChannelLocked(name);
            }
        }
        deliver(batch);
    }

    void RealtimeHub::setSubscriberAuth(const std::string &client_id, RealtimeAuthSnapshot auth) {
        std::lock_guard lock(m_mutex);
        if (auto it = m_subscribers.find(client_id); it != m_subscribers.end()) {
            it->second.auth = std::move(auth);
        }
    }

    TopicAccessResult RealtimeHub::entityTopicAccess(const std::vector<std::string> &topics,
                                                     const RealtimeAuthSnapshot &auth) const {
        std::vector<std::string> entity_topics;
        std::ranges::copy_if(topics, std::back_inserter(entity_topics), [](const std::string &topic) {
            return !topic.empty() && !isChannelTopic(topic);
        });
        return entity_topics.empty() ? TopicAccessResult{} : filterAuthorizedTopics(m_app, entity_topics, auth);
    }

    TopicAccessResult RealtimeHub::authorizeTopicsLocked(const std::vector<std::string> &topics,
                                                         const RealtimeAuthSnapshot &auth,
                                                         const std::string &client_id,
                                                         const TopicAccessResult &entity_access) const {
        TopicAccessResult result;
        const auto caps = limits();

        for (const auto &topic : topics) {
            if (topic.empty() || !isChannelTopic(topic)) {
                continue;
            }

            const auto name = channelNameFromTopic(topic);
            if (!isValidChannelName(name, caps.max_channel_name_length)) {
                result.denied.push_back(deniedEntry(topic, "Invalid channel name.", 400));
                continue;
            }

            auto ch = m_channels.find(name);
            if (ch == m_channels.end()) {
                result.denied.push_back(deniedEntry(topic, "Channel not found.", 404));
                continue;
            }

            if (!channelAclAllows(ch->second.subscribe, auth, ch->second.owner_entity, ch->second.owner_id)) {
                const int status = isAuthenticatedSnapshot(auth) ? 403 : 401;
                result.denied.push_back(deniedEntry(topic, "Subscribe denied for this channel.", status));
                continue;
            }

            const bool already = !client_id.empty() && m_index.contains(topic, client_id);
            if (!already && m_index.subscriberCount(topic) >= caps.max_channel_subscribers) {
                result.denied.push_back(deniedEntry(topic, "Channel subscriber limit reached.", 400));
                continue;
            }

            result.granted.push_back(topic);
        }

        result.granted.insert(result.granted.end(), entity_access.granted.begin(), entity_access.granted.end());
        result.denied.insert(result.denied.end(), entity_access.denied.begin(), entity_access.denied.end());

        return result;
    }

    TopicAccessResult RealtimeHub::filterTopics(const std::vector<std::string> &topics,
                                                const RealtimeAuthSnapshot &auth) const {
        const auto entity_access = entityTopicAccess(topics, auth);
        std::lock_guard lock(m_mutex);
        return authorizeTopicsLocked(topics, auth, {}, entity_access);
    }

    TopicAccessResult RealtimeHub::setSubscriberTopics(const std::string &client_id,
                                                       const std::vector<std::string> &topics) {
        RealtimeAuthSnapshot auth;
        {
            std::lock_guard lock(m_mutex);
            if (const auto it = m_subscribers.find(client_id); it != m_subscribers.end()) {
                auth = it->second.auth;
            }
        }
        const auto entity_access = entityTopicAccess(topics, auth);

        std::lock_guard lock(m_mutex);
        auto it = m_subscribers.find(client_id);
        if (it == m_subscribers.end()) {
            TopicAccessResult missing;
            missing.denied.push_back(deniedEntry("", "Client session not found", 404));
            return missing;
        }

        auto access = authorizeTopicsLocked(topics, it->second.auth, client_id, entity_access);
        std::set<std::string> next(access.granted.begin(), access.granted.end());
        unindexTopicsLocked(client_id, it->second.topics);
        it->second.topics = next;
        indexTopicsLocked(client_id, next);
        return access;
    }

    json RealtimeHub::formatEntityChange(const json &change_event, const std::string &topic) const {
        auto entity = change_event.value("entity", std::string{});
        auto row_id = change_event.value("row_id", std::string{});
        auto operation = change_event.value("type", std::string{});
        toLowerCase(operation);

        json data = (operation == "insert" || operation == "update")
                        ? change_event.value("new_data", json(nullptr))
                        : json(nullptr);
        if (data.is_object() && data.contains("password")) {
            data.erase("password");
        }

        return {
            {"topic", topic},
            {"action", operation},
            {"timestamp", change_event.contains("timestamp") ? change_event["timestamp"] : json(nullptr)},
            {"row_id", row_id},
            {"entity", entity},
            {"data", data}
        };
    }

    RealtimeFrame RealtimeHub::makeEntityFrames(const json &event, const bool row_topic) const {
        const auto entity = event.value("entity", std::string{});
        const auto row_id = event.value("row_id", std::string{});
        const auto topic = row_topic ? entity + ":" + row_id : entity;
        auto sse = formatEntityChange(event, topic);
        auto ws = sse;
        ws["type"] = "change";

        RealtimeFrame frame;
        frame.sse_event = "change";
        frame.sse_payload = std::make_shared<const std::string>(sse.dump());
        frame.ws_payload = std::make_shared<const std::string>(ws.dump());
        return frame;
    }

    void RealtimeHub::broadcastEntityChange(const json &change_event) {
        json event = change_event;
        redactChangeEvent(m_app, event);

        const auto entity = event.value("entity", std::string{});
        const auto row_id = event.value("row_id", std::string{});
        if (entity.empty()) {
            return;
        }

        const auto entity_frame = makeEntityFrames(event, false);
        const auto row_frame = makeEntityFrames(event, true);

        // Rules that read the row are checked for every change, because the row may
        // have moved to another owner since the client subscribed.
        std::optional<MbAccessRule> list_rule;
        std::optional<MbAccessRule> get_rule;
        if (m_app.hasEntity(entity)) {
            const auto model = m_app.entity(entity);
            if (auto rule = model.listRule(); ruleReadsRecord(rule)) list_rule = std::move(rule);
            if (auto rule = model.getRule(); ruleReadsRecord(rule)) get_rule = std::move(rule);
        }
        const auto row_key = event.contains("new_data") && event["new_data"].is_object() ? "new_data" : "old_data";
        const json row = event.value(row_key, json(nullptr));
        const auto allows = [&row](const std::optional<MbAccessRule> &rule, const RealtimeAuthSnapshot &auth) {
            if (!rule.has_value() || isAdminSnapshot(auth)) return true;
            return row.is_object() &&
                   evaluateAccessRule(*rule, {.auth = auth.auth, .verification = auth.verification, .record = &row}) ==
                   MbAccessEvalResult::Allow;
        };

        std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> batch;
        {
            std::lock_guard lock(m_mutex);
            const auto ids = m_index.lookupUnion({entity, entity + ":" + row_id, entity + ":*"});
            for (const auto &client_id : ids) {
                auto it = m_subscribers.find(client_id);
                if (it == m_subscribers.end() || !it->second.outbound) {
                    continue;
                }
                const auto &topics = it->second.topics;
                const auto &auth = it->second.auth;
                if (topics.contains(entity + ":" + row_id) && allows(get_rule, auth)) {
                    batch.emplace_back(it->second.outbound, row_frame);
                } else if ((topics.contains(entity) || topics.contains(entity + ":*")) && allows(list_rule, auth)) {
                    batch.emplace_back(it->second.outbound, entity_frame);
                }
            }
        }
        deliver(batch);
    }

    ChannelOpResult RealtimeHub::createChannel(const RealtimeAuthSnapshot &auth, const json &body) {
        ChannelOpResult result;
        if (!isAuthenticatedSnapshot(auth)) {
            result.status = 401;
            result.error = "Authentication required to create a channel.";
            return result;
        }

        const auto caps = limits();
        const auto name = body.value("name", std::string{});
        if (!isValidChannelName(name, caps.max_channel_name_length)) {
            result.status = 400;
            result.error = "Invalid channel name.";
            return result;
        }

        const auto publish = body.value("publish", std::string{"auth"});
        const auto subscribe = body.value("subscribe", std::string{"auth"});
        if (!isValidChannelAcl(publish) || !isValidChannelAcl(subscribe)) {
            result.status = 400;
            result.error = "publish and subscribe must be public, auth, or owner.";
            return result;
        }

        const auto [owner_entity, owner_id] = realtimeAuthIdentity(auth);
        std::lock_guard lock(m_mutex);
        if (m_channels.contains(name)) {
            result.status = 409;
            result.error = "Channel already exists.";
            return result;
        }
        if (m_channels.size() >= caps.max_channels) {
            result.status = 400;
            result.error = "Channel limit reached.";
            return result;
        }

        RealtimeChannel channel;
        channel.name = name;
        channel.publish = publish;
        channel.subscribe = subscribe;
        channel.owner_entity = owner_entity;
        channel.owner_id = owner_id;
        m_channels.emplace(name, channel);

        result.ok = true;
        result.status = 201;
        result.data = {
            {"name", name},
            {"topic", channelTopicForName(name)},
            {"publish", publish},
            {"subscribe", subscribe}
        };
        return result;
    }

    ChannelOpResult RealtimeHub::publishChannel(const RealtimeAuthSnapshot &auth,
                                                const std::string &name,
                                                const json &payload) {
        ChannelOpResult result;
        const auto caps = limits();
        if (!isValidChannelName(name, caps.max_channel_name_length)) {
            result.status = 400;
            result.error = "Invalid channel name.";
            return result;
        }

        const auto dumped = payload.dump();
        if (dumped.size() > caps.max_channel_payload_bytes) {
            result.status = 400;
            result.error = "Channel payload exceeds the configured size limit.";
            return result;
        }

        RealtimeFrame frame;
        std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> batch;
        {
            std::lock_guard lock(m_mutex);
            auto it = m_channels.find(name);
            if (it == m_channels.end()) {
                result.status = 404;
                result.error = "Channel not found.";
                return result;
            }
            if (!channelAclAllows(it->second.publish, auth, it->second.owner_entity, it->second.owner_id)) {
                result.status = isAuthenticatedSnapshot(auth) ? 403 : 401;
                result.error = "Publish denied for this channel.";
                return result;
            }
            frame = makeChannelMessageFrame(name, payload);
            collectChannelFramesLocked(name, frame, batch);
        }
        deliver(batch);

        result.ok = true;
        result.status = 200;
        result.data = {{"topic", channelTopicForName(name)}, {"delivered", batch.size()}};
        return result;
    }

    ChannelOpResult RealtimeHub::deleteChannel(const RealtimeAuthSnapshot &auth, const std::string &name) {
        ChannelOpResult result;
        if (!isAuthenticatedSnapshot(auth)) {
            result.status = 401;
            result.error = "Authentication required to delete a channel.";
            return result;
        }

        std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> batch;
        {
            std::lock_guard lock(m_mutex);
            auto it = m_channels.find(name);
            if (it == m_channels.end()) {
                result.status = 404;
                result.error = "Channel not found.";
                return result;
            }

            const auto [entity, id] = realtimeAuthIdentity(auth);
            if (!isAdminSnapshot(auth) && (it->second.owner_entity != entity || it->second.owner_id != id)) {
                result.status = 403;
                result.error = "Only the channel owner can delete this channel.";
                return result;
            }

            auto frame = makeChannelClosedFrame(name, "deleted");
            collectChannelFramesLocked(name, frame, batch);
            dropChannelLocked(name);
        }
        deliver(batch);

        result.ok = true;
        result.status = 200;
        result.data = {{"name", name}, {"topic", channelTopicForName(name)}};
        return result;
    }

    ChannelOpResult RealtimeHub::listChannels(const RealtimeAuthSnapshot &auth) const {
        ChannelOpResult result;
        if (!isAuthenticatedSnapshot(auth)) {
            result.status = 401;
            result.error = "Authentication required to list channels.";
            return result;
        }
        if (!isAdminSnapshot(auth)) {
            result.status = 403;
            result.error = "Admin authentication required to list channels.";
            return result;
        }

        std::vector<json> items;
        {
            std::lock_guard lock(m_mutex);
            items.reserve(m_channels.size());
            for (const auto &[name, channel] : m_channels) {
                const auto topic = channelTopicForName(name);
                items.push_back({
                    {"name", name},
                    {"topic", topic},
                    {"owner_entity", channel.owner_entity},
                    {"owner_id", channel.owner_id},
                    {"publish", channel.publish},
                    {"subscribe", channel.subscribe},
                    {"subscribers", m_index.subscriberCount(topic)}
                });
            }
        }
        std::ranges::sort(items, [](const json &left, const json &right) {
            return left["name"].get_ref<const std::string &>() < right["name"].get_ref<const std::string &>();
        });

        result.ok = true;
        result.status = 200;
        result.data = json(std::move(items));
        return result;
    }

    void RealtimeHub::bindScriptRequest(MbRequest *req) {
        t_script_request = req;
    }

    // Bound JS request auth first; otherwise owner_entity/owner_id, first admin, then synthetic inprocess/script.
    RealtimeAuthSnapshot RealtimeHub::callerAuth(const json &opts) const {
        if (t_script_request != nullptr) {
            return resolveRealtimeAuth(t_script_request->mbApp(),
                                       resolveRealtimeToken(t_script_request->drogonRequest()));
        }

        const auto owner_entity = stringOpt(opts, "owner_entity");
        const auto owner_id = stringOpt(opts, "owner_id");
        if (owner_entity.is_string() && owner_id.is_string() &&
            !owner_entity.get<std::string>().empty() && !owner_id.get<std::string>().empty()) {
            return makeInProcessAuth(m_app, owner_entity.get<std::string>(), owner_id.get<std::string>());
        }

        if (m_app.hasEntity("mb_admins")) {
            try {
                const auto admins = m_app.entity("mb_admins").list({{"pagination", {{"limit", 1}}}});
                if (!admins.empty() && admins.front().contains("id") && admins.front()["id"].is_string()) {
                    return makeInProcessAuth(m_app, "mb_admins", admins.front()["id"].get<std::string>());
                }
            } catch (...) {
            }
        }

        return makeInProcessAuth(m_app, "inprocess", "script");
    }

    ChannelOpResult RealtimeHub::createChannelForCaller(const json &body, const json &opts) {
        return createChannel(callerAuth(opts), body);
    }

    ChannelOpResult RealtimeHub::publishChannelForCaller(const std::string &name, const json &payload,
                                                         const json &opts) {
        return publishChannel(callerAuth(opts), name, payload);
    }

    ChannelOpResult RealtimeHub::deleteChannelForCaller(const std::string &name, const json &opts) {
        return deleteChannel(callerAuth(opts), name);
    }

    size_t RealtimeHub::sseCount() const {
        std::lock_guard lock(m_mutex);
        return m_sse_count;
    }

    size_t RealtimeHub::wsCount() const {
        std::lock_guard lock(m_mutex);
        return m_ws_count;
    }

    size_t RealtimeHub::channelCount() const {
        std::lock_guard lock(m_mutex);
        return m_channels.size();
    }

    bool RealtimeHub::hasSubscriber(const std::string &client_id) const {
        std::lock_guard lock(m_mutex);
        return m_subscribers.contains(client_id);
    }

    bool RealtimeHub::hasEntitySubscribers(const std::string &entity, const std::string &row_id) const {
        if (entity.empty()) {
            return false;
        }
        std::lock_guard lock(m_mutex);
        return m_index.subscriberCount(entity) > 0
            || (!row_id.empty() && m_index.subscriberCount(entity + ":" + row_id) > 0)
            || m_index.subscriberCount(entity + ":*") > 0;
    }

    std::shared_ptr<RealtimeOutbound> RealtimeHub::outbound(const std::string &client_id) const {
        std::lock_guard lock(m_mutex);
        if (auto it = m_subscribers.find(client_id); it != m_subscribers.end()) {
            return it->second.outbound;
        }
        return nullptr;
    }

    bool RealtimeHub::enqueueTo(const std::string &client_id, RealtimeFrame frame) {
        std::shared_ptr<RealtimeOutbound> outbound;
        {
            std::lock_guard lock(m_mutex);
            if (auto it = m_subscribers.find(client_id); it != m_subscribers.end()) {
                outbound = it->second.outbound;
            }
        }
        if (!outbound) {
            return false;
        }
        return outbound->enqueue(std::move(frame));
    }
}
