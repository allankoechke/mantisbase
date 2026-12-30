#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

namespace {
constexpr const char *kPdf = "%PDF-1.4\n1 0 obj\n<<>>\nendobj\n";
constexpr const char *kPdf2 = "%PDF-1.4\n2 0 obj\n<<>>\nendobj\n";
// 1x1 PNG. The upload path checks the PNG signature.
const std::string kPng = std::string("\x89PNG\r\n\x1a\n", 8) + "custom-file-inline";
}

class IntegrationFilesTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());

        const auto settings = client->Patch("/api/v1/sys/settings/config", adminHeaders(),
                                            nlohmann::json{{"maxFileSize", 10 * 1024 * 1024}}.dump(),
                                            "application/json");
        ASSERT_TRUE(settings != nullptr);
        ASSERT_EQ(settings->status, 200) << settings->body;

        const nlohmann::json schema = {
            {"name", "file_docs"},
            {"type", "base"},
            {"rules", TestHelpers::publicAccessRules()},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "document"}, {"type", "file"}},
                {{"name", "gallery"}, {"type", "file"}, {"multiple", true}, {"maxSelect", 5}}
            })}
        };
        auto created = client->Post("/api/v1/schemas", adminHeaders(), schema.dump(), "application/json");
        ASSERT_TRUE(created != nullptr);
        ASSERT_EQ(created->status, 201) << created->body;
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "file_docs", adminToken);
        MbServerFixture::TearDown();
    }

    TestHttp::Headers adminHeaders() const {
        return {{"Authorization", "Bearer " + adminToken}};
    }

    std::unique_ptr<TestHttp::Response> postMultipart(
        const std::string &path,
        const std::vector<std::pair<std::string, std::string>> &fields,
        const std::vector<TestHttp::MultipartFile> &files) {
        const auto [body, content_type] = TestHttp::buildMultipart(fields, files);
        return client->Post(path, adminHeaders(), body, content_type);
    }

    std::unique_ptr<TestHttp::Response> patchMultipart(
        const std::string &path,
        const std::vector<std::pair<std::string, std::string>> &fields,
        const std::vector<TestHttp::MultipartFile> &files) {
        const auto [body, content_type] = TestHttp::buildMultipart(fields, files);
        return client->Patch(path, adminHeaders(), body, content_type);
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
};

TEST_F(IntegrationFilesTest, CreateReplaceDeleteAndKeepOmittedFiles) {
    auto created = postMultipart("/api/v1/entities/file_docs", {{"title", "Report"}}, {
        {"document", "notes.pdf", kPdf, "application/pdf"}
    });
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    auto created_body = nlohmann::json::parse(created->body);
    const auto id = created_body["data"]["id"].get<std::string>();
    const auto first_name = created_body["data"]["document"].get<std::string>();
    ASSERT_FALSE(first_name.empty());

    auto served = client->Get("/api/v1/files/file_docs/" + first_name);
    ASSERT_TRUE(served != nullptr);
    EXPECT_EQ(served->status, 200) << served->body;

    const auto catalog = mantis().files().findCatalogFile("file_docs", first_name);
    ASSERT_TRUE(catalog.has_value());
    EXPECT_EQ((*catalog)["record_id"], id);
    EXPECT_EQ((*catalog)["field_name"], "document");
    EXPECT_EQ((*catalog)["original_name"], "notes.pdf");
    EXPECT_EQ((*catalog)["owner_entity"], "mb_admins");
    EXPECT_FALSE((*catalog)["owner_id"].get<std::string>().empty());

    auto replaced = patchMultipart("/api/v1/entities/file_docs/" + id, {}, {
        {"document", "updated.pdf", kPdf2, "application/pdf"}
    });
    ASSERT_TRUE(replaced != nullptr);
    ASSERT_EQ(replaced->status, 200) << replaced->body;
    const auto second_name = nlohmann::json::parse(replaced->body)["data"]["document"].get<std::string>();
    EXPECT_NE(second_name, first_name);

    auto old_gone = client->Get("/api/v1/files/file_docs/" + first_name);
    ASSERT_TRUE(old_gone != nullptr);
    EXPECT_EQ(old_gone->status, 404);

    auto omitted = client->Patch("/api/v1/entities/file_docs/" + id, {},
                                 nlohmann::json{{"title", "Renamed"}}.dump(), "application/json");
    ASSERT_TRUE(omitted != nullptr);
    ASSERT_EQ(omitted->status, 200) << omitted->body;
    EXPECT_EQ(nlohmann::json::parse(omitted->body)["data"]["document"], second_name);

    auto still_there = client->Get("/api/v1/files/file_docs/" + second_name);
    ASSERT_TRUE(still_there != nullptr);
    EXPECT_EQ(still_there->status, 200);

    auto cleared = client->Patch("/api/v1/entities/file_docs/" + id, {},
                                 nlohmann::json{{"document", nullptr}}.dump(), "application/json");
    ASSERT_TRUE(cleared != nullptr);
    ASSERT_EQ(cleared->status, 200) << cleared->body;
    EXPECT_TRUE(nlohmann::json::parse(cleared->body)["data"]["document"].is_null());

    auto deleted = client->Get("/api/v1/files/file_docs/" + second_name);
    ASSERT_TRUE(deleted != nullptr);
    EXPECT_EQ(deleted->status, 404);
    EXPECT_FALSE(mantis().files().findCatalogFile("file_docs", second_name).has_value());
}

TEST_F(IntegrationFilesTest, RejectsOversizeMismatchedAndTraversalUploads) {
    std::string huge(10 * 1024 * 1024 + 8, 'a');
    auto oversized = postMultipart("/api/v1/entities/file_docs", {{"title", "Huge"}}, {
        {"document", "notes.txt", huge, "text/plain"}
    });
    ASSERT_TRUE(oversized != nullptr);
    EXPECT_EQ(oversized->status, 413) << oversized->body;

    const std::string exe = std::string("MZ") + std::string(64, '\0');
    auto mismatch = postMultipart("/api/v1/entities/file_docs", {{"title", "Fake"}}, {
        {"document", "notes.pdf", exe, "application/pdf"}
    });
    ASSERT_TRUE(mismatch != nullptr);
    EXPECT_EQ(mismatch->status, 415) << mismatch->body;

    auto traversal = client->Get("/api/v1/files/file_docs/..%2Fsecret.pdf");
    ASSERT_TRUE(traversal != nullptr);
    EXPECT_EQ(traversal->status, 400) << traversal->body;
}

TEST_F(IntegrationFilesTest, CapsGalleryAndAppendsWithModifier) {
    std::vector<TestHttp::MultipartFile> five;
    for (int i = 0; i < 5; ++i) {
        five.push_back({"gallery", "g" + std::to_string(i) + ".pdf", kPdf, "application/pdf"});
    }
    auto created = postMultipart("/api/v1/entities/file_docs", {{"title", "Gallery"}}, five);
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    auto body = nlohmann::json::parse(created->body);
    const auto id = body["data"]["id"].get<std::string>();
    ASSERT_EQ(body["data"]["gallery"].size(), 5u);

    auto sixth = patchMultipart("/api/v1/entities/file_docs/" + id, {}, {
        {"gallery+", "extra.pdf", kPdf2, "application/pdf"}
    });
    ASSERT_TRUE(sixth != nullptr);
    EXPECT_EQ(sixth->status, 400) << sixth->body;

    auto listed = client->Get("/api/v1/entities/file_docs/" + id);
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    EXPECT_EQ(nlohmann::json::parse(listed->body)["data"]["gallery"].size(), 5u);
}

TEST_F(IntegrationFilesTest, ServesThroughCatalogAndOwningRecordRule) {
    const nlohmann::json users = {
        {"name", "file_users"},
        {"type", "auth"},
        {"rules", {
            {"list", {{"mode", "auth"}}},
            {"get", {{"mode", "auth"}}},
            {"add", {{"mode", "public"}}},
            {"update", {{"mode", "auth"}}},
            {"delete", {{"mode", ""}}}
        }},
        {"fields", nlohmann::json::array({
            {{"name", "name"}, {"type", "string"}, {"required", true}},
            {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
            {{"name", "password"}, {"type", "password"}, {"required", true}}
        })}
    };
    auto users_created = client->Post("/api/v1/schemas", adminHeaders(), users.dump(), "application/json");
    ASSERT_TRUE(users_created != nullptr);
    ASSERT_TRUE(users_created->status == 201 || users_created->status == 200) << users_created->body;

    const auto password = TestConfig::getTestPassword();
    client->Post("/api/v1/entities/file_users", adminHeaders(),
                 nlohmann::json{{"name", "Owner"}, {"email", "owner@files.test"}, {"password", password}}.dump(),
                 "application/json");
    client->Post("/api/v1/entities/file_users", adminHeaders(),
                 nlohmann::json{{"name", "Other"}, {"email", "other@files.test"}, {"password", password}}.dump(),
                 "application/json");
    const auto owner_token = TestHelpers::loginUser(*client, "file_users", "owner@files.test", password);
    const auto other_token = TestHelpers::loginUser(*client, "file_users", "other@files.test", password);
    ASSERT_FALSE(owner_token.empty());
    ASSERT_FALSE(other_token.empty());

    auto owners = client->Get(R"(/api/v1/entities/file_users?filter={"email":"owner@files.test"})", adminHeaders());
    ASSERT_TRUE(owners != nullptr);
    ASSERT_EQ(owners->status, 200) << owners->body;
    auto owner_list = nlohmann::json::parse(owners->body);
    ASSERT_TRUE(owner_list["data"]["items"].is_array()) << owners->body;
    ASSERT_FALSE(owner_list["data"]["items"].empty()) << owners->body;
    const auto owner_id = owner_list["data"]["items"][0]["id"].get<std::string>();

    const nlohmann::json owned = {
        {"name", "file_owned"},
        {"type", "base"},
        {"rules", {
            {"list", {{"mode", "public"}}},
            {"get", {{"mode", "custom"}, {"expr", "@auth.id == @record.owner_id"}}},
            {"add", {{"mode", "auth"}}},
            {"update", {{"mode", "auth"}}},
            {"delete", {{"mode", "auth"}}}
        }},
        {"fields", nlohmann::json::array({
            {{"name", "owner_id"}, {"type", "string"}, {"required", true}},
            {{"name", "document"}, {"type", "file"}}
        })}
    };
    auto owned_created = client->Post("/api/v1/schemas", adminHeaders(), owned.dump(), "application/json");
    ASSERT_TRUE(owned_created != nullptr);
    ASSERT_EQ(owned_created->status, 201) << owned_created->body;

    const auto [body, content_type] = TestHttp::buildMultipart(
        {{"owner_id", owner_id}},
        {{"document", "owned.pdf", kPdf, "application/pdf"}});
    auto uploaded = client->Post("/api/v1/entities/file_owned",
                                 {{"Authorization", "Bearer " + owner_token}}, body, content_type);
    ASSERT_TRUE(uploaded != nullptr);
    ASSERT_EQ(uploaded->status, 201) << uploaded->body;
    const auto filename = nlohmann::json::parse(uploaded->body)["data"]["document"].get<std::string>();

    auto owner_get = client->Get("/api/v1/files/file_owned/" + filename,
                                 {{"Authorization", "Bearer " + owner_token}});
    ASSERT_TRUE(owner_get != nullptr);
    EXPECT_EQ(owner_get->status, 200) << owner_get->body;

    auto guest_get = client->Get("/api/v1/files/file_owned/" + filename);
    ASSERT_TRUE(guest_get != nullptr);
    EXPECT_EQ(guest_get->status, 401) << guest_get->body;

    auto other_get = client->Get("/api/v1/files/file_owned/" + filename,
                                 {{"Authorization", "Bearer " + other_token}});
    ASSERT_TRUE(other_get != nullptr);
    EXPECT_EQ(other_get->status, 403) << other_get->body;

    const auto disk = std::filesystem::path(mantis().dataDir()) / "files" / "file_owned" / filename;
    ASSERT_TRUE(std::filesystem::exists(disk));
    std::filesystem::remove(disk);
    auto missing = client->Get("/api/v1/files/file_owned/" + filename,
                               {{"Authorization", "Bearer " + owner_token}});
    ASSERT_TRUE(missing != nullptr);
    EXPECT_EQ(missing->status, 404) << missing->body;

    TestHelpers::cleanupTestEntity(*client, "file_owned", adminToken);
    TestHelpers::cleanupTestEntity(*client, "file_users", adminToken);
}

TEST_F(IntegrationFilesTest, ProtectedFieldsAndPerFileRuleOverrides) {
    const nlohmann::json locked = {
        {"name", "file_locked"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "document"}, {"type", "file"}, {"protected", true}}
        })}
    };
    auto locked_schema = client->Post("/api/v1/schemas", adminHeaders(), locked.dump(), "application/json");
    ASSERT_TRUE(locked_schema != nullptr);
    ASSERT_EQ(locked_schema->status, 201) << locked_schema->body;

    auto locked_upload = postMultipart("/api/v1/entities/file_locked", {{"title", "Secret"}}, {
        {"document", "secret.pdf", kPdf, "application/pdf"}
    });
    ASSERT_TRUE(locked_upload != nullptr);
    ASSERT_EQ(locked_upload->status, 201) << locked_upload->body;
    const auto locked_name = nlohmann::json::parse(locked_upload->body)["data"]["document"].get<std::string>();

    auto guest_locked = client->Get("/api/v1/files/file_locked/" + locked_name);
    ASSERT_TRUE(guest_locked != nullptr);
    EXPECT_EQ(guest_locked->status, 401) << guest_locked->body;

    auto admin_locked = client->Get("/api/v1/files/file_locked/" + locked_name, adminHeaders());
    ASSERT_TRUE(admin_locked != nullptr);
    EXPECT_EQ(admin_locked->status, 200) << admin_locked->body;

    auto first = postMultipart("/api/v1/entities/file_docs", {{"title", "Public"}}, {
        {"document", "public.pdf", kPdf, "application/pdf"}
    });
    auto second = postMultipart("/api/v1/entities/file_docs", {{"title", "Private"}}, {
        {"document", "private.pdf", kPdf2, "application/pdf"}
    });
    ASSERT_EQ(first->status, 201) << first->body;
    ASSERT_EQ(second->status, 201) << second->body;
    const auto public_name = nlohmann::json::parse(first->body)["data"]["document"].get<std::string>();
    const auto private_name = nlohmann::json::parse(second->body)["data"]["document"].get<std::string>();

    auto invalid = client->Patch("/api/v1/files/file_docs/" + private_name, adminHeaders(),
                                 nlohmann::json{{"get", {{"mode", "custom"}, {"expr", "auth.id == @record.owner"}}}}.dump(),
                                 "application/json");
    ASSERT_TRUE(invalid != nullptr);
    EXPECT_EQ(invalid->status, 400) << invalid->body;

    auto patched = client->Patch("/api/v1/files/file_docs/" + private_name, adminHeaders(),
                                 nlohmann::json{{"get", {{"mode", "auth"}}}}.dump(), "application/json");
    ASSERT_TRUE(patched != nullptr);
    ASSERT_EQ(patched->status, 200) << patched->body;

    auto guest_public = client->Get("/api/v1/files/file_docs/" + public_name);
    ASSERT_TRUE(guest_public != nullptr);
    EXPECT_EQ(guest_public->status, 200) << guest_public->body;

    auto guest_private = client->Get("/api/v1/files/file_docs/" + private_name);
    ASSERT_TRUE(guest_private != nullptr);
    EXPECT_EQ(guest_private->status, 401) << guest_private->body;

    auto admin_private = client->Get("/api/v1/files/file_docs/" + private_name, adminHeaders());
    ASSERT_TRUE(admin_private != nullptr);
    EXPECT_EQ(admin_private->status, 200) << admin_private->body;

    TestHelpers::cleanupTestEntity(*client, "file_locked", adminToken);
}

TEST_F(IntegrationFilesTest, CustomScriptFilesRequireAuthAndOwner) {
    auto guest_upload = client->Post("/api/v1/files",
                                     TestHttp::buildMultipart({}, {{"file", "notes.pdf", kPdf, "application/pdf"}}).first,
                                     TestHttp::buildMultipart({}, {{"file", "notes.pdf", kPdf, "application/pdf"}}).second);
    ASSERT_TRUE(guest_upload != nullptr);
    EXPECT_EQ(guest_upload->status, 401) << guest_upload->body;

    const auto [body, content_type] = TestHttp::buildMultipart({}, {{"file", "notes.pdf", kPdf, "application/pdf"}});
    auto uploaded = client->Post("/api/v1/files", adminHeaders(), body, content_type);
    ASSERT_TRUE(uploaded != nullptr);
    ASSERT_EQ(uploaded->status, 201) << uploaded->body;
    const auto stored = nlohmann::json::parse(uploaded->body)["data"]["filename"].get<std::string>();
    ASSERT_FALSE(stored.empty());

    auto listed = client->Get("/api/v1/files", adminHeaders());
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    EXPECT_FALSE(nlohmann::json::parse(listed->body)["data"].empty());

    auto served = client->Get("/api/v1/files/@scripts/" + stored, adminHeaders());
    ASSERT_TRUE(served != nullptr);
    EXPECT_EQ(served->status, 200) << served->body;
    EXPECT_EQ(served->header("Content-Disposition"), "attachment; filename=\"" + stored + "\"");
    EXPECT_EQ(served->header("X-Content-Type-Options"), "nosniff");

    const auto [png_body, png_type] = TestHttp::buildMultipart({}, {{"file", "pixel.png", kPng, "image/png"}});
    auto png_uploaded = client->Post("/api/v1/files", adminHeaders(), png_body, png_type);
    ASSERT_TRUE(png_uploaded != nullptr);
    ASSERT_EQ(png_uploaded->status, 201) << png_uploaded->body;
    const auto png_stored = nlohmann::json::parse(png_uploaded->body)["data"]["filename"].get<std::string>();
    auto png_served = client->Get("/api/v1/files/@scripts/" + png_stored, adminHeaders());
    ASSERT_TRUE(png_served != nullptr);
    EXPECT_EQ(png_served->status, 200) << png_served->body;
    EXPECT_EQ(png_served->header("Content-Disposition"), "inline; filename=\"" + png_stored + "\"");
    EXPECT_EQ(png_served->header("X-Content-Type-Options"), "nosniff");
    auto png_removed = client->Delete("/api/v1/files/@scripts/" + png_stored, adminHeaders());
    ASSERT_TRUE(png_removed != nullptr);
    EXPECT_EQ(png_removed->status, 200) << png_removed->body;

    auto guest_get = client->Get("/api/v1/files/@scripts/" + stored);
    ASSERT_TRUE(guest_get != nullptr);
    EXPECT_EQ(guest_get->status, 401) << guest_get->body;

    auto traversal = client->Get("/api/v1/files/@scripts/..%2Fsecret.pdf", adminHeaders());
    ASSERT_TRUE(traversal != nullptr);
    EXPECT_EQ(traversal->status, 400) << traversal->body;

    const nlohmann::json users = {
        {"name", "file_script_users"},
        {"type", "auth"},
        {"rules", {
            {"list", {{"mode", "auth"}}},
            {"get", {{"mode", "auth"}}},
            {"add", {{"mode", "public"}}},
            {"update", {{"mode", "auth"}}},
            {"delete", {{"mode", ""}}}
        }},
        {"fields", nlohmann::json::array({
            {{"name", "name"}, {"type", "string"}, {"required", true}},
            {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
            {{"name", "password"}, {"type", "password"}, {"required", true}}
        })}
    };
    ASSERT_EQ(client->Post("/api/v1/schemas", adminHeaders(), users.dump(), "application/json")->status, 201);
    const auto password = TestConfig::getTestPassword();
    client->Post("/api/v1/entities/file_script_users", adminHeaders(),
                 nlohmann::json{{"name", "Pat"}, {"email", "pat@files.test"}, {"password", password}}.dump(),
                 "application/json");
    const auto user_token = TestHelpers::loginUser(*client, "file_script_users", "pat@files.test", password);
    ASSERT_FALSE(user_token.empty());

    auto other_get = client->Get("/api/v1/files/@scripts/" + stored, {{"Authorization", "Bearer " + user_token}});
    ASSERT_TRUE(other_get != nullptr);
    EXPECT_EQ(other_get->status, 403) << other_get->body;

    auto invalid = client->Patch("/api/v1/files/@scripts/" + stored, adminHeaders(),
                                 nlohmann::json{{"get", {{"mode", "custom"}, {"expr", "@auth.nope == 1"}}}}.dump(),
                                 "application/json");
    ASSERT_TRUE(invalid != nullptr);
    EXPECT_EQ(invalid->status, 400) << invalid->body;

    auto opened = client->Patch("/api/v1/files/@scripts/" + stored, adminHeaders(),
                                nlohmann::json{{"get", {{"mode", "auth"}}}}.dump(), "application/json");
    ASSERT_TRUE(opened != nullptr);
    ASSERT_EQ(opened->status, 200) << opened->body;
    auto allowed = client->Get("/api/v1/files/@scripts/" + stored, {{"Authorization", "Bearer " + user_token}});
    ASSERT_TRUE(allowed != nullptr);
    EXPECT_EQ(allowed->status, 200) << allowed->body;

    auto removed = client->Delete("/api/v1/files/@scripts/" + stored, adminHeaders());
    ASSERT_TRUE(removed != nullptr);
    EXPECT_EQ(removed->status, 200) << removed->body;

    TestHelpers::cleanupTestEntity(*client, "file_script_users", adminToken);
}
