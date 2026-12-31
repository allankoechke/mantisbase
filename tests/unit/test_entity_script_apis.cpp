#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cctype>
#include <string>

#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/models/entity.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/entity_schema_field.h"
#include "mantisbase/core/realtime_hub.h"
#include "mantisbase/utils/utils.h"
#include "../common/test_fixture.h"

namespace {

std::string uniqueEntityName(const std::string &prefix) {
    auto id = mb::generateShortId(10);
    for (char &c: id) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!std::isalnum(static_cast<unsigned char>(c))) {
            c = 'a';
        }
    }
    return prefix + "_" + id;
}

} // namespace

class EntityScriptApiTest : public MbAppFixture {
};

TEST_F(EntityScriptApiTest, TrustedExpandLoadsRelatedRowsWithoutHttpRules) {
    const auto authors_name = uniqueEntityName("script_authors");
    const auto posts_name = uniqueEntityName("script_posts");

    mb::MbEntitySchema authors{mantis(), authors_name, "base"};
    authors.addField(mb::MbEntitySchemaField("name", "string").setRequired(true));
    mb::MbEntitySchema::createTable(authors);

    mb::MbEntitySchema posts{mantis(), posts_name, "base"};
    posts.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    posts.addField(mb::MbEntitySchemaField("author", "string").setForeignKey(authors_name));
    mb::MbEntitySchema::createTable(posts);

    const auto author = mantis().entity(authors_name).create({{"name", "Ada"}});
    const auto post = mantis().entity(posts_name).create({{"title", "Notes"}, {"author", author["id"]}});

    const auto listed = mantis().entity(posts_name).list({{"expand", "author"}});
    ASSERT_EQ(listed.size(), 1u);
    ASSERT_TRUE(listed.front()["author"].is_object());
    EXPECT_EQ(listed.front()["author"]["name"], "Ada");
    EXPECT_FALSE(listed.front()["author"].contains("password"));

    const auto read = mantis().entity(posts_name).read(post["id"].get<std::string>(), {{"expand", nlohmann::json::array({"author"})}});
    ASSERT_TRUE(read.has_value());
    ASSERT_TRUE((*read)["author"].is_object());
    EXPECT_EQ((*read)["author"]["id"], author["id"]);
}

TEST_F(EntityScriptApiTest, BatchCreateUpdateAndDelete) {
    const auto name = uniqueEntityName("script_batch");
    mb::MbEntitySchema schema{mantis(), name, "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    mb::MbEntitySchema::createTable(schema);
    auto entity = mantis().entity(name);

    const auto created = entity.createMany({
        {{"title", "one"}},
        {{"title", "two"}}
    });
    EXPECT_EQ(created["ok"], 2);
    EXPECT_EQ(created["failed"], 0);
    ASSERT_EQ(created["items"].size(), 2u);
    const auto first_id = created["items"][0]["data"]["id"].get<std::string>();
    const auto second_id = created["items"][1]["data"]["id"].get<std::string>();

    const auto updated = entity.updateMany({
        {{"id", first_id}, {"title", "uno"}}
    });
    EXPECT_EQ(updated["ok"], 1);
    EXPECT_EQ(updated["items"][0]["data"]["title"], "uno");

    const auto removed = entity.removeMany({first_id, {{"id", second_id}}});
    EXPECT_EQ(removed["ok"], 2);
    EXPECT_EQ(entity.countRecords(), 0);

    EXPECT_THROW((void)entity.createMany(nlohmann::json::array()), mb::MbException);
}

TEST_F(EntityScriptApiTest, InProcessChannelCreatePublishDelete) {
    auto &hub = mantis().router().sseMgr().hub();
    const auto created = hub.createChannelForCaller({{"name", uniqueEntityName("ch")}, {"publish", "public"}});
    ASSERT_TRUE(created.ok) << created.error;
    const auto name = created.data["name"].get<std::string>();

    const auto published = hub.publishChannelForCaller(name, {{"msg", "hi"}});
    EXPECT_TRUE(published.ok) << published.error;

    const auto deleted = hub.deleteChannelForCaller(name);
    EXPECT_TRUE(deleted.ok) << deleted.error;
}
