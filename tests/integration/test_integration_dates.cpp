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

class IntegrationDateDefaultsTest : public IntegrationDatesTest {
protected:
    const std::string schemaPath = "/api/v1/schemas/date_defaults";

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "date_defaults", adminToken);
        IntegrationDatesTest::TearDown();
    }

    static json dateField(const std::string &name, const json &fallback, const std::string &type = "date") {
        return {{"name", name}, {"type", type}, {"constraints", {{"default_value", fallback}}}};
    }

    std::unique_ptr<TestHttp::Response> createSchema(const json &fields) {
        const json schema = {{"name", "date_defaults"}, {"type", "base"}, {"fields", fields}};
        return client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    }

    std::unique_ptr<TestHttp::Response> patchField(const json &field) {
        const json patch = {{"fields", json::array({field})}};
        return client->Patch(schemaPath, headers, patch.dump(), "application/json");
    }

    json storedField(const std::string &name) {
        const auto schema = data(client->Get(schemaPath, headers), 200);
        for (const auto &field: schema["schema"]["fields"]) {
            if (field["name"] == name) return field;
        }
        ADD_FAILURE() << "missing field " << name;
        return json::object();
    }

    json storedDefault(const std::string &name) { return storedField(name)["constraints"]["default_value"]; }

    json setDefault(const std::string &name, const json &fallback) {
        return {{"id", storedField(name)["id"]}, {"constraints", {{"default_value", fallback}}}};
    }

    json rowWithDefaults() {
        return data(client->Post("/api/v1/entities/date_defaults", headers, "{}", "application/json"), 201);
    }
};

TEST_F(IntegrationDateDefaultsTest, DefaultsAreStoredAsUtc) {
    data(createSchema(json::array({dateField("due", "2026-01-02T03:04:05+03:00"),
                                   dateField("label", "2026-05-06T07:08:09Z", "string")})), 201);
    EXPECT_EQ(storedDefault("due"), "2026-01-02 00:04:05");
    EXPECT_EQ(rowWithDefaults().value("due", ""), "2026-01-02 00:04:05");

    data(patchField(dateField("added", "2026-03-04")), 200);
    EXPECT_EQ(storedDefault("added"), "2026-03-04 00:00:00");
    EXPECT_EQ(rowWithDefaults().value("added", ""), "2026-03-04 00:00:00");

    data(patchField(setDefault("due", "2026-01-02T22:00:00-05:00")), 200);
    EXPECT_EQ(storedDefault("due"), "2026-01-03 03:00:00");
    EXPECT_EQ(rowWithDefaults().value("due", ""), "2026-01-03 03:00:00");

    data(patchField({{"id", storedField("label")["id"]}, {"type", "date"}}), 200);
    EXPECT_EQ(storedDefault("label"), "2026-05-06 07:08:09");
    EXPECT_EQ(rowWithDefaults().value("label", ""), "2026-05-06 07:08:09");

    data(patchField(setDefault("due", nullptr)), 200);
    EXPECT_TRUE(rowWithDefaults()["due"].is_null());
}

TEST_F(IntegrationDateDefaultsTest, InvalidDefaultsAreRejected) {
    for (const json &value: std::vector<json>{"not a date", "2026-02-30", "", 42}) {
        SCOPED_TRACE(value.dump());
        auto res = createSchema(json::array({dateField("due", value)}));
        ASSERT_TRUE(res != nullptr);
        EXPECT_EQ(res->status, 400) << res->body;
        EXPECT_NE(res->body.find("`due`"), std::string::npos) << res->body;
    }

    data(createSchema(json::array({dateField("due", "2026-01-02"), dateField("label", "soon", "string")})), 201);
    data(patchField(setDefault("due", "tomorrow")), 400);
    data(patchField(dateField("added", "tomorrow")), 400);
    data(patchField({{"id", storedField("label")["id"]}, {"type", "date"}}), 400);
    EXPECT_EQ(storedDefault("due"), "2026-01-02 00:00:00");
    EXPECT_EQ(storedField("label")["type"], "string");
}

TEST_F(IntegrationDateDefaultsTest, LegacyInvalidDefaultDoesNotBlockOtherChanges) {
    auto created = data(createSchema(json::array({dateField("due", "2026-01-02"),
                                                  {{"name", "title"}, {"type", "string"}}})), 201);
    auto stored = created["schema"];
    for (auto &field: stored["fields"]) {
        if (field["name"] == "due") field["constraints"]["default_value"] = "legacy";
    }
    const auto id = created["id"].get<std::string>();
    {
        const auto sql = mantis().db().session();
        *sql << "UPDATE mb_tables SET schema = :schema WHERE id = :id", soci::use(stored), soci::use(id);
    }

    // Changing another default rebuilds the table on SQLite.
    data(patchField(setDefault("title", "untitled")), 200);
    auto renamed = setDefault("due", "legacy");
    renamed["name"] = "deadline";
    data(patchField(renamed), 200);
    EXPECT_EQ(storedDefault("deadline"), "legacy");

    data(patchField(setDefault("deadline", "still wrong")), 400);
    data(patchField(setDefault("deadline", "2026-07-08")), 200);
    EXPECT_EQ(rowWithDefaults().value("deadline", ""), "2026-07-08 00:00:00");
}

TEST_F(IntegrationDatesTest, ReadsLegacySqliteDatetimeColumn) {
    if (mantis().dbType() != "sqlite3") GTEST_SKIP() << "SQLite only";
    const auto sql = mantis().db().session();
    *sql << "CREATE TEMP TABLE legacy_dates (due datetime)";
    *sql << "INSERT INTO legacy_dates VALUES ('2026-01-02 03:04:05')";
    soci::row row;
    *sql << "SELECT due FROM legacy_dates", soci::into(row);
    *sql << "DROP TABLE legacy_dates";
    ASSERT_EQ(row.get_properties(0).get_data_type(), soci::dt_date);
    EXPECT_EQ(mb::dbDateToString("sqlite3", row, 0), "2026-01-02 03:04:05");
}
