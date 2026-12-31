/**
 * @file realtime_hub.h
 * @brief Shared SSE/WebSocket topic index, outbound queues, and in-memory channels.
 */

#ifndef MANTISBASE_REALTIME_HUB_H
#define MANTISBASE_REALTIME_HUB_H

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include <trantor/net/EventLoop.h>
#include <trantor/net/TcpConnection.h>

#include "realtime_session.h"
#include "types.h"

namespace mb {
    class MantisBase;
    class MbRequest;

    using json = nlohmann::json;

    enum class RealtimeTransport { Sse, WebSocket };

    struct RealtimeLimits {
        size_t max_sse_connections = 1024;
        size_t max_ws_connections = 1024;
        size_t max_topics_per_session = 50;
        size_t max_outbound_messages = 256;
        size_t max_outbound_bytes = 1048576;
        size_t max_channel_name_length = 64;
        size_t max_channel_payload_bytes = 65536;
        size_t max_channels = 256;
        size_t max_channel_subscribers = 1024;
    };

    [[nodiscard]] RealtimeLimits realtimeLimitsFromSettings(const json &configs);

    [[nodiscard]] bool isChannelTopic(const std::string &topic);
    [[nodiscard]] std::string channelNameFromTopic(const std::string &topic);
    [[nodiscard]] std::string channelTopicForName(const std::string &name);
    [[nodiscard]] bool isValidChannelName(const std::string &name, size_t max_length);
    [[nodiscard]] bool isValidChannelAcl(const std::string &mode);
    [[nodiscard]] bool channelAclAllows(const std::string &mode,
                                        const RealtimeAuthSnapshot &snap,
                                        const std::string &owner_entity,
                                        const std::string &owner_id);

    /** Reverse index of topic -> subscriber client IDs. */
    class RealtimeTopicIndex {
    public:
        void add(const std::string &client_id, const std::set<std::string> &topics);
        void remove(const std::string &client_id, const std::set<std::string> &topics);
        void replace(const std::string &client_id,
                     const std::set<std::string> &old_topics,
                     const std::set<std::string> &new_topics);
        void eraseClient(const std::string &client_id, const std::set<std::string> &topics);
        void eraseTopic(const std::string &topic);

        [[nodiscard]] std::vector<std::string> lookup(const std::string &topic) const;
        [[nodiscard]] std::vector<std::string> lookupUnion(const std::vector<std::string> &topics) const;
        [[nodiscard]] size_t subscriberCount(const std::string &topic) const;
        [[nodiscard]] bool contains(const std::string &topic, const std::string &client_id) const;
        [[nodiscard]] size_t topicCount() const;

    private:
        std::unordered_map<std::string, std::unordered_set<std::string>> m_topicSubs;
    };

    struct RealtimeFrame {
        std::string sse_event;
        std::shared_ptr<const std::string> sse_payload;
        std::shared_ptr<const std::string> ws_payload;
    };

    /**
     * Bounded per-connection outbound queue. Drain is scheduled onto the
     * connection event loop so fan-out does not block on a slow writer.
     */
    class RealtimeOutbound : public std::enable_shared_from_this<RealtimeOutbound> {
    public:
        using SendFn = std::function<bool(const RealtimeFrame &)>;
        using CloseFn = std::function<void()>;

        RealtimeOutbound(RealtimeTransport transport, SendFn send, CloseFn close);

        void attachConnection(const trantor::TcpConnectionPtr &conn, size_t high_water_bytes);
        void setLimits(size_t max_messages, size_t max_bytes);

        /** @return false when the queue overflowed and the subscriber was dropped. */
        bool enqueue(RealtimeFrame frame);
        void drainNow();
        void setManualDrain(bool manual);
        void markDropped();

        [[nodiscard]] bool dropped() const;
        [[nodiscard]] size_t queuedMessages() const;
        [[nodiscard]] size_t queuedBytes() const;
        [[nodiscard]] RealtimeTransport transport() const { return m_transport; }

    private:
        void scheduleDrain();
        void drainLocked();
        [[nodiscard]] size_t frameBytes(const RealtimeFrame &frame) const;

        RealtimeTransport m_transport;
        SendFn m_send;
        CloseFn m_close;
        trantor::EventLoop *m_loop{nullptr};
        mutable std::mutex m_mutex;
        std::deque<RealtimeFrame> m_queue;
        size_t m_queued_bytes{0};
        size_t m_max_messages{256};
        size_t m_max_bytes{1048576};
        bool m_paused{false};
        bool m_drain_scheduled{false};
        bool m_manual_drain{false};
        std::atomic<bool> m_dropped{false};
    };

    struct RealtimeChannel {
        std::string name;
        std::string publish{"auth"};
        std::string subscribe{"auth"};
        std::string owner_entity;
        std::string owner_id;
    };

    struct ChannelOpResult {
        bool ok{false};
        int status{500};
        std::string error;
        json data = json::object();
    };

    /**
     * Process-local realtime hub shared by SSE and WebSocket.
     * Channel state lives only in memory and is cleared on restart.
     */
    class RealtimeHub {
    public:
        explicit RealtimeHub(const MantisBase &app);

        [[nodiscard]] RealtimeLimits limits() const;

        bool tryReserveSse();
        void releaseSseReservation();
        bool tryReserveWs();
        void releaseWsReservation();

        bool addSubscriber(const std::string &client_id,
                           RealtimeTransport transport,
                           RealtimeAuthSnapshot auth,
                           const std::set<std::string> &topics,
                           std::shared_ptr<RealtimeOutbound> outbound);
        void removeSubscriber(const std::string &client_id);
        void setSubscriberAuth(const std::string &client_id, RealtimeAuthSnapshot auth);
        TopicAccessResult setSubscriberTopics(const std::string &client_id,
                                              const std::vector<std::string> &topics);
        TopicAccessResult filterTopics(const std::vector<std::string> &topics,
                                       const RealtimeAuthSnapshot &auth) const;

        void broadcastEntityChange(const json &change_event);
        ChannelOpResult createChannel(const RealtimeAuthSnapshot &auth, const json &body);
        ChannelOpResult publishChannel(const RealtimeAuthSnapshot &auth,
                                       const std::string &name,
                                       const json &payload);
        ChannelOpResult deleteChannel(const RealtimeAuthSnapshot &auth, const std::string &name);
        /** List every channel with its owner, modes, and subscriber count. Admin only. */
        ChannelOpResult listChannels(const RealtimeAuthSnapshot &auth) const;

        /**
         * Bind the current JS route request so in-process channel helpers can
         * reuse that caller's auth. Pass `nullptr` to clear the binding.
         */
        static void bindScriptRequest(MbRequest *req);

        /**
         * Auth for in-process channel helpers.
         *
         * Uses the bound script request when present. Otherwise reads optional
         * `owner_entity` / `owner_id` from @p opts, or falls back to the first
         * admin, then a synthetic in-process identity.
         */
        [[nodiscard]] RealtimeAuthSnapshot callerAuth(const json &opts = json::object()) const;

        /** Create a channel using @ref callerAuth. */
        ChannelOpResult createChannelForCaller(const json &body, const json &opts = json::object());
        /** Publish to a channel using @ref callerAuth. */
        ChannelOpResult publishChannelForCaller(const std::string &name, const json &payload,
                                                const json &opts = json::object());
        /** Delete a channel using @ref callerAuth. */
        ChannelOpResult deleteChannelForCaller(const std::string &name, const json &opts = json::object());

        [[nodiscard]] size_t sseCount() const;
        [[nodiscard]] size_t wsCount() const;
        [[nodiscard]] size_t channelCount() const;
        [[nodiscard]] bool hasSubscriber(const std::string &client_id) const;
        /** True when any SSE/WS client is subscribed to the entity, row, or `entity:*` topic. */
        [[nodiscard]] bool hasEntitySubscribers(const std::string &entity, const std::string &row_id) const;
        [[nodiscard]] std::shared_ptr<RealtimeOutbound> outbound(const std::string &client_id) const;

        bool enqueueTo(const std::string &client_id, RealtimeFrame frame);

    private:
        struct Subscriber {
            std::string client_id;
            RealtimeTransport transport{RealtimeTransport::Sse};
            RealtimeAuthSnapshot auth;
            std::set<std::string> topics;
            std::shared_ptr<RealtimeOutbound> outbound;
        };

        void indexTopicsLocked(const std::string &client_id, const std::set<std::string> &topics);
        void unindexTopicsLocked(const std::string &client_id, const std::set<std::string> &topics);
        void closeOwnedChannelsLocked(const std::string &owner_entity,
                                      const std::string &owner_id,
                                      const std::string &reason,
                                      std::vector<std::pair<std::string, RealtimeFrame>> &pending);
        void collectChannelFramesLocked(const std::string &name,
                                        const RealtimeFrame &frame,
                                        std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> &out);
        void dropChannelLocked(const std::string &name);
        [[nodiscard]] bool ownerHasSessionLocked(const std::string &owner_entity,
                                                 const std::string &owner_id) const;
        void deliver(const std::vector<std::pair<std::shared_ptr<RealtimeOutbound>, RealtimeFrame>> &batch);
        [[nodiscard]] json formatEntityChange(const json &event, const std::string &topic) const;
        [[nodiscard]] RealtimeFrame makeEntityFrames(const json &event, bool row_topic) const;
        [[nodiscard]] RealtimeFrame makeChannelMessageFrame(const std::string &name, const json &payload) const;
        [[nodiscard]] RealtimeFrame makeChannelClosedFrame(const std::string &name, const std::string &reason) const;
        [[nodiscard]] TopicAccessResult authorizeTopicsLocked(const std::vector<std::string> &topics,
                                                              const RealtimeAuthSnapshot &auth,
                                                              const std::string &client_id,
                                                              const TopicAccessResult &entity_access) const;
        /** Access for the entity topics in @p topics. Reads rows, so call it without the hub lock. */
        [[nodiscard]] TopicAccessResult entityTopicAccess(const std::vector<std::string> &topics,
                                                          const RealtimeAuthSnapshot &auth) const;

        const MantisBase &m_app;
        mutable std::mutex m_mutex;
        RealtimeTopicIndex m_index;
        std::unordered_map<std::string, Subscriber> m_subscribers;
        std::unordered_map<std::string, RealtimeChannel> m_channels;
        size_t m_sse_count{0};
        size_t m_ws_count{0};
        size_t m_sse_reserved{0};
        size_t m_ws_reserved{0};
    };
}

#endif // MANTISBASE_REALTIME_HUB_H
