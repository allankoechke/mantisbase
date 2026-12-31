#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../common/test_config.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

class IntegrationDatesTest : public MbServerFixture {
protected:
    using json = nlohmann::json;
    const std::string path = "/api/v1/entities/date_events";

    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());
        headers = {{"Authorization", "Bearer " + adminToken}};

        const json schema = {
            {"name", "date_events"},
            {"type", "base"},
            {"fields", json::array({{{"name", "due"}, {"type", "date"}}})}
        };
        auto res = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
        ASSERT_TRUE(res != nullptr);
        ASSERT_EQ(res->status, 201) << res->body;
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "date_events", adminToken);
        MbServerFixture::TearDown();
    }

    std::unique_ptr<TestHttp::Response> create(const json &due) {
        return client->Post(path, headers, json{{"due", due}}.dump(), "application/json");
    }

    std::unique_ptr<TestHttp::Response> update(const std::string &id, const json &due) {
        return client->Patch(path + "/" + id, headers, json{{"due", due}}.dump(), "application/json");
    }

    static json data(const std::unique_ptr<TestHttp::Response> &res, int status) {
        EXPECT_TRUE(res != nullptr);
        if (!res) return json::object();
        EXPECT_EQ(res->status, status) << res->body;
        return json::parse(res->body).value("data", json::object());
    }

    int countDue(const std::string &filterValue) {
        auto filter = json{{"due", filterValue}}.dump();
        // A JSON escape keeps the `+` intact in the query string.
        if (const auto plus = filter.find('+'); plus != std::string::npos) {
            filter.replace(plus, 1, "\\u002b");
        }
        return data(client->Get(path + "?filter=" + filter, headers), 200).value("items_count", -1);
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    TestHttp::Headers headers;
};

TEST_F(IntegrationDatesTest, ReturnedValueRoundTrips) {
    const auto created = data(create("2026-01-02T03:04:05Z"), 201);
    ASSERT_EQ(created.value("due", ""), "2026-01-02 03:04:05");
    const auto id = created["id"].get<std::string>();

    EXPECT_EQ(data(update(id, created["due"]), 200).value("due", ""), "2026-01-02 03:04:05");
    EXPECT_EQ(data(client->Get(path + "/" + id, headers), 200).value("due", ""), "2026-01-02 03:04:05");
    EXPECT_EQ(data(create(created["due"]), 201).value("due", ""), "2026-01-02 03:04:05");
}

TEST_F(IntegrationDatesTest, WritesAndFiltersAgree) {
    const auto id = data(create(nullptr), 201).value("id", "");
    ASSERT_FALSE(id.empty());

    const std::vector<std::pair<std::string, std::string>> cases = {
        {"2026-01-02 03:04:05", "2026-01-02 03:04:05"},
        {"2026-01-02T03:04:05+03:00", "2026-01-02 00:04:05"},
        {"2026-01-02T22:00:00-05:00", "2026-01-03 03:00:00"},
        {"2026-01-02T03:04", "2026-01-02 03:04:00"},
        {"2026-01-02", "2026-01-02 00:00:00"},
        {"1960-05-06T07:08:09Z", "1960-05-06 07:08:09"},
    };
    for (const auto &[input, expected] : cases) {
        SCOPED_TRACE(input);
        EXPECT_EQ(data(update(id, input), 200).value("due", ""), expected);
        EXPECT_EQ(countDue(input), 1);

        const auto created = data(create(input), 201);
        EXPECT_EQ(created.value("due", ""), expected);
        EXPECT_EQ(countDue(input), 2);
        client->Delete(path + "/" + created.value("id", ""), headers);
    }
}

TEST_F(IntegrationDatesTest, InvalidValuesAreRejected) {
    const auto id = data(create("2026-01-02 03:04:05"), 201).value("id", "");
    ASSERT_FALSE(id.empty());

    const std::vector<json> invalid = {
        "not a date", "2026-13-45", "2026-02-30", "2026-01-02T03:04:05 extra", 1767323045, true
    };
    for (const auto &value : invalid) {
        SCOPED_TRACE(value.dump());
        auto created = create(value);
        ASSERT_TRUE(created != nullptr);
        EXPECT_EQ(created->status, 400) << created->body;
        EXPECT_NE(created->body.find("`due`"), std::string::npos) << created->body;

        auto updated = update(id, value);
        ASSERT_TRUE(updated != nullptr);
        EXPECT_EQ(updated->status, 400) << updated->body;
    }

    const auto listed = data(client->Get(path, headers), 200);
    ASSERT_EQ(listed.value("items_count", 0), 1);
    EXPECT_EQ(listed["items"][0]["due"], "2026-01-02 03:04:05");
}

TEST_F(IntegrationDatesTest, EmptyStringClearsValue) {
    const auto created = data(create(""), 201);
    ASSERT_TRUE(created.contains("due"));
    EXPECT_TRUE(created["due"].is_null());

    const auto id = created["id"].get<std::string>();
    data(update(id, "2026-01-02"), 200);
    const auto cleared = data(update(id, ""), 200);
    ASSERT_TRUE(cleared.contains("due"));
    EXPECT_TRUE(cleared["due"].is_null());
}
