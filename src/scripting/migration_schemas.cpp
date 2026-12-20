#include "mantisbase/scripting/migration_schemas.h"

#ifdef MB_SCRIPTING_ENABLED

#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/mantisbase.h"

#include <fmt/format.h>
#include <unordered_map>

namespace mb {
    namespace {
        json withExistingFieldIds(const json &patch, const json &current) {
            json out = patch;
            if (!out.contains("fields") || !out["fields"].is_array())
                return out;
            if (!current.contains("fields") || !current["fields"].is_array())
                return out;

            std::unordered_map<std::string, std::string> ids_by_name;
            for (const auto &field: current["fields"]) {
                if (field.contains("name") && field.contains("id"))
                    ids_by_name[field["name"].get<std::string>()] = field["id"].get<std::string>();
            }

            for (auto &field: out["fields"]) {
                if (field.contains("id") || !field.contains("name") || !field["name"].is_string())
                    continue;
                const auto name = field["name"].get<std::string>();
                if (ids_by_name.contains(name))
                    field["id"] = ids_by_name[name];
            }
            return out;
        }
    }

    MbMigrationSchemas::MbMigrationSchemas(MantisBase &app) : m_app(app) {}

    MbScriptJson MbMigrationSchemas::create(const MbScriptJson &schema) const {
        auto entity = MbEntitySchema::fromSchema(m_app, schema.value);
        if (const auto err = entity.validate(); err.has_value())
            throw MbException(400, err.value());
        return MbScriptJson(MbEntitySchema::createTable(entity));
    }

    MbScriptJson MbMigrationSchemas::update(const std::string &name, const MbScriptJson &patch) const {
        const auto id = MbEntitySchema::genEntityId(name);
        const auto current = MbEntitySchema::getTable(m_app, id).at("schema");
        return MbScriptJson(MbEntitySchema::updateTable(m_app, id, withExistingFieldIds(patch.value, current)));
    }

    void MbMigrationSchemas::drop(const std::string &name) const {
        if (name.starts_with("mb_"))
            throw MbException(400, fmt::format("Cannot drop system entity `{}`", name));
        MbEntitySchema::dropTable(m_app, MbEntitySchema::genEntityId(name));
    }
}

#endif // MB_SCRIPTING_ENABLED
