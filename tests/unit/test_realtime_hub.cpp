#include <gtest/gtest.h>

#include "mantisbase/core/realtime_hub.h"
#include "mantisbase/core/realtime_session.h"

TEST(RealtimeHub, TopicIndexLookupUnionAndReplace) {
    mb::RealtimeTopicIndex index;
    index.add("a", {"posts", "posts:1"});
    index.add("b", {"posts:*"});
    index.add("c", {"comments"});
    index.add("d", {"ch:room"});

    const auto posts = index.lookupUnion({"posts", "posts:1", "posts:*"});
    ASSERT_EQ(posts.size(), 2u);
    EXPECT_TRUE(index.contains("posts", "a"));
    EXPECT_TRUE(index.contains("posts:*", "b"));
    EXPECT_FALSE(index.contains("posts", "c"));
    EXPECT_EQ(index.subscriberCount("ch:room"), 1u);

    index.replace("a", {"posts", "posts:1"}, {"comments"});
    EXPECT_FALSE(index.contains("posts", "a"));
    EXPECT_TRUE(index.contains("comments", "a"));

    index.eraseClient("d", {"ch:room"});
    EXPECT_EQ(index.subscriberCount("ch:room"), 0u);
    index.eraseTopic("comments");
    EXPECT_EQ(index.subscriberCount("comments"), 0u);
}

TEST(RealtimeHub, ChannelNameAndAclHelpers) {
    EXPECT_TRUE(mb::isChannelTopic("ch:room"));
    EXPECT_EQ(mb::channelNameFromTopic("ch:room"), "room");
    EXPECT_EQ(mb::channelTopicForName("room"), "ch:room");
    EXPECT_TRUE(mb::isValidChannelName("room-1", 64));
    EXPECT_FALSE(mb::isValidChannelName("room:1", 64));
    EXPECT_FALSE(mb::isValidChannelName("", 64));
    EXPECT_TRUE(mb::isValidChannelAcl("public"));
    EXPECT_TRUE(mb::isValidChannelAcl("auth"));
    EXPECT_TRUE(mb::isValidChannelAcl("owner"));
    EXPECT_FALSE(mb::isValidChannelAcl("admin"));

    const auto guest = mb::makeGuestAuthSnapshot();
    mb::RealtimeAuthSnapshot user;
    user.auth = {
        {"type", "user"},
        {"entity", "users"},
        {"id", "user-1"},
        {"user", {{"id", "user-1"}, {"entity", "users"}}}
    };
    user.verification = {{"verified", true}, {"error", ""}};

    mb::RealtimeAuthSnapshot other = user;
    other.auth["id"] = "user-2";
    other.auth["user"]["id"] = "user-2";

    EXPECT_TRUE(mb::channelAclAllows("public", guest, "users", "user-1"));
    EXPECT_FALSE(mb::channelAclAllows("auth", guest, "users", "user-1"));
    EXPECT_TRUE(mb::channelAclAllows("auth", user, "users", "user-1"));
    EXPECT_TRUE(mb::channelAclAllows("owner", user, "users", "user-1"));
    EXPECT_FALSE(mb::channelAclAllows("owner", other, "users", "user-1"));
    EXPECT_FALSE(mb::channelAclAllows("owner", guest, "users", "user-1"));

    mb::RealtimeAuthSnapshot admin = user;
    admin.auth["type"] = "admin";
    admin.auth["entity"] = "mb_admins";
    admin.auth["id"] = "admin-1";
    EXPECT_TRUE(mb::channelAclAllows("owner", admin, "users", "user-1"));
}

TEST(RealtimeHub, OutboundQueueOverflowDropsOnlyThatSubscriber) {
    int closed_a = 0;
    int closed_b = 0;
    auto make = [](int &closed) {
        auto outbound = std::make_shared<mb::RealtimeOutbound>(
            mb::RealtimeTransport::WebSocket,
            [](const mb::RealtimeFrame &) { return true; },
            [&closed] { ++closed; });
        outbound->setManualDrain(true);
        outbound->setLimits(1, 1024);
        return outbound;
    };

    auto slow = make(closed_a);
    auto fast = make(closed_b);

    mb::RealtimeFrame frame;
    frame.ws_payload = std::make_shared<const std::string>(R"({"ok":true})");

    EXPECT_TRUE(slow->enqueue(frame));
    EXPECT_FALSE(slow->enqueue(frame));
    EXPECT_TRUE(slow->dropped());
    EXPECT_EQ(closed_a, 1);

    EXPECT_TRUE(fast->enqueue(frame));
    EXPECT_FALSE(fast->dropped());
    EXPECT_EQ(closed_b, 0);
    EXPECT_EQ(fast->queuedMessages(), 1u);
}
