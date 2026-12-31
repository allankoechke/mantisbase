#include <utility>

#include "../../include/mantisbase/core/sse.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/utils/uuidv7.h"
#include "../../include/mantisbase/utils/utils.h"

mb::MbSSESession::MbSSESession(
    std::string client_id,
    const std::set<std::string> &topics,
    drogon::ResponseStreamPtr stream,
    RealtimeAuthSnapshot auth)
    : m_clientID(std::move(client_id)),
      m_topics(topics),
      m_stream(std::move(stream)),
      m_isActive(true),
      m_lastActivity(std::chrono::steady_clock::now()),
      m_connectedAt(m_lastActivity),
      m_auth(std::move(auth)) {
}

bool mb::MbSSESession::sendEvent(const std::string &eventType, const json &data) {
    std::string payload;
    payload += "event: " + eventType + "\n";
    payload += "data: " + data.dump() + "\n\n";
    return sendRaw(payload);
}

bool mb::MbSSESession::sendRaw(const std::string &frame) {
    std::lock_guard lock(m_mutex);
    if (!m_isActive || !m_stream)
        return false;

    if (!m_stream->send(frame)) {
        m_isActive = false;
        return false;
    }

    m_lastActivity = std::chrono::steady_clock::now();
    return true;
}

bool mb::MbSSESession::isInterestedIn(const json &change_event) const {
    const std::string event_table = change_event["entity"].get<std::string>();
    const std::string event_row_id = change_event["row_id"].get<std::string>();

    std::lock_guard<std::mutex> lock(m_topicsMutex);
    if (m_topics.contains(event_table))
        return true;

    std::string specific_topic = event_table + ":" + event_row_id;
    if (m_topics.contains(specific_topic))
        return true;

    std::string wildcard_topic = event_table + ":*";
    if (m_topics.contains(wildcard_topic))
        return true;

    return false;
}

mb::json mb::MbSSESession::formatEvent(const json &change_event) const {
    auto table = change_event["entity"].get<std::string>();
    auto row_id = change_event["row_id"].get<std::string>();
    auto operation = change_event["type"].get<std::string>();

    toLowerCase(operation);
    std::string matched_topic = table;

    {
        const std::string specific_topic = format("{}:{}", table, row_id);
        std::lock_guard<std::mutex> lock(m_topicsMutex);
        if (m_topics.contains(specific_topic)) {
            matched_topic = specific_topic;
        }
    }

    json data = operation=="insert" || operation == "update" ? change_event["new_data"] : nullptr;

    if (data.is_object() && data.contains("password"))
        data.erase("password");

    return {
        {"topic", matched_topic},
        {"action", operation},
        {"timestamp", change_event["timestamp"]},
        {"row_id", row_id},
        {"entity", table},
        {"data", data}
    };
}

void mb::MbSSESession::updateActivity() {
    std::lock_guard lock(m_mutex);
    m_lastActivity = std::chrono::steady_clock::now();
}

void mb::MbSSESession::updateTopics(const std::set<std::string> &topics) {
    std::lock_guard<std::mutex> lock(m_topicsMutex);
    m_topics = topics;
}

std::chrono::steady_clock::time_point mb::MbSSESession::getLastActivity() const {
    std::lock_guard lock(m_mutex);
    return m_lastActivity;
}

std::chrono::steady_clock::time_point mb::MbSSESession::getConnectedAt() const { return m_connectedAt; }

void mb::MbSSESession::close() {
    std::lock_guard lock(m_mutex);
    m_isActive = false;
    if (m_stream) {
        m_stream->close();
        m_stream.reset();
    }
}

bool mb::MbSSESession::isActive() const { return m_isActive; }

const std::string &mb::MbSSESession::getClientID() const { return m_clientID; }

std::set<std::string> mb::MbSSESession::getTopics() const {
    std::lock_guard<std::mutex> lock(m_topicsMutex);
    return m_topics;
}

void mb::MbSSESession::setTopics(const std::set<std::string> &topics) {
    std::lock_guard<std::mutex> lock(m_topicsMutex);
    m_topics = topics;
    updateActivity();
}

mb::RealtimeAuthSnapshot &mb::MbSSESession::authSnapshot() { return m_auth; }

const mb::RealtimeAuthSnapshot &mb::MbSSESession::authSnapshot() const { return m_auth; }

void mb::MbSSESession::setAuthSnapshot(mb::RealtimeAuthSnapshot auth) {
    m_auth = std::move(auth);
}

void mb::MbSSESession::attachConnection(trantor::TcpConnectionPtr conn) {
    std::lock_guard lock(m_mutex);
    m_conn = std::move(conn);
}

bool mb::MbSSESession::connectionClosed() const {
    std::lock_guard lock(m_mutex);
    return m_conn && m_conn->disconnected();
}
