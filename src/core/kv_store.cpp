#include "../../include/mantisbase/core/kv_store.h"
#include "../../include/mantisbase/core/route_registry.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/core/database.h"
#include "../../include/mantisbase/core/exceptions.h"
#include "../../include/mantisbase/utils/name_id.h"
#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/core/types.h"
#include "../../include/mantisbase/core/middlewares.h"
#include "../../include/mantisbase/core/router.h"
#include "../../include/mantisbase/core/email.h"
#include "../../include/mantisbase/core/migrations.h"

#include <soci/soci.h>

namespace mb
{
    namespace
    {
        constexpr int kDefaultMaxFileSize = 10 * 1024 * 1024;
        constexpr int kDefaultLogRetentionDays = 5;

        std::string configRowId()
        {
            return "mbs_" + encodeNameSqid("configs");
        }

        bool looksLikeSettings(const json &value)
        {
            return value.is_object() && (value.contains("orgName") || value.contains("smtp") ||
                                         value.contains("siteDomain"));
        }

        void syncDatabaseDebugLogs(json &settings)
        {
            if (!settings.contains("databaseDebugLogs") || !settings["databaseDebugLogs"].is_boolean())
                settings["databaseDebugLogs"] = false;
            MbLogger::setDatabaseDebugLogs(settings["databaseDebugLogs"].get<bool>());
        }

        bool isAdminPalette(const std::string &value)
        {
            return value == "mantis" || value == "ocean" || value == "gold" || value == "ember" || value == "slate";
        }

        void fillAppearanceDefaults(json &settings)
        {
            if (!settings.is_object() || settings.empty())
            {
                return;
            }
            if (!settings.contains("adminPalette") || !settings["adminPalette"].is_string()
                || !isAdminPalette(settings["adminPalette"].get<std::string>()))
            {
                settings["adminPalette"] = "mantis";
            }
            if (!settings.contains("adminDarkMode") || !settings["adminDarkMode"].is_boolean())
            {
                settings["adminDarkMode"] = false;
            }
        }

        json defaultSmtp()
        {
            return {
                {"host", ""},
                {"port", 587},
                {"user", ""},
                {"password", ""},
                {"from", ""},
                {"tls", true}
            };
        }

        json defaultSettings()
        {
            return {
                {"orgName", "ACME Corp"},
                {"siteDomain", "https://acme.example.com"},
                {"corsAllowedOrigins", json::array({
                    "http://localhost:3000",
                    "http://127.0.0.1:3000"
                })},
                {"maxFileSize", kDefaultMaxFileSize},
                {"logRetentionDays", kDefaultLogRetentionDays},
                {"databaseDebugLogs", false},
                {"adminPalette", "mantis"},
                {"adminDarkMode", false},
                {"disableAdminRegistration", false},
                {"disableSchemaMutations", false},
                {"emailVerificationRequired", false},
                {"sessionTimeout", 24 * 60 * 60},
                {"adminSessionTimeout", 1 * 60 * 60},
                {"jwtEnableSetIssuer", false},
                {"jwtEnableSetAudience", false},
                {"realtimeMaxSseConnections", 1024},
                {"realtimeMaxWsConnections", 1024},
                {"realtimeMaxTopicsPerSession", 50},
                {"realtimeMaxOutboundMessages", 256},
                {"realtimeMaxOutboundBytes", 1048576},
                {"realtimeMaxChannelNameLength", 64},
                {"realtimeMaxChannelPayloadBytes", 65536},
                {"realtimeMaxChannels", 256},
                {"realtimeMaxChannelSubscribers", 1024},
                {"smtp", defaultSmtp()}
            };
        }
    }

    MbKVStore::MbKVStore(MantisBase &app) : mApp(app) {}

    bool MbKVStore::setupRoutes()
    {
        try
        {
            setupConfigRoutes();
        }
        catch (const std::exception &e)
        {
            mApp.logger().critical("Route Setup Error",
                                   fmt::format("Error setting up settings routes: {}", e.what()));
            return false;
        }

        return true;
    }

    void MbKVStore::migrate()
    {
        const auto sql = mApp.db().session();
        const auto id = configRowId();

        json settings;
        *sql << "SELECT value FROM mb_store WHERE id = :id LIMIT 1", soci::use(id), soci::into(settings);
        if (sql->got_data())
        {
            m_configs = settings;
            fillAppearanceDefaults(m_configs);
            syncDatabaseDebugLogs(m_configs);
            mApp.logger().trace("Config Loaded", "Application settings loaded from database.");
            mApp.mailer().applySettings(m_configs);
            return;
        }

        std::string legacy_id;
        json legacy_value;
        int row_count = 0;
        const soci::rowset<soci::row> rows = (sql->prepare << "SELECT id, value FROM mb_store");
        for (const auto &row: rows)
        {
            ++row_count;
            const auto row_id = row.get<std::string>(0);
            const auto row_value = row.get<json>(1);
            if (row_count == 1 || looksLikeSettings(row_value))
            {
                legacy_id = row_id;
                legacy_value = row_value;
                if (looksLikeSettings(row_value))
                    break;
            }
        }

        if (!legacy_id.empty())
        {
            *sql << "UPDATE mb_store SET id = :id WHERE id = :old_id",
                soci::use(id), soci::use(legacy_id);
            m_configs = legacy_value;
            fillAppearanceDefaults(m_configs);
            syncDatabaseDebugLogs(m_configs);
            mApp.mailer().applySettings(m_configs);
            mApp.logger().info("Config Migrated", "Rewrote the settings row to a portable id.");
            return;
        }

        const std::time_t current_t = time(nullptr);
        const std::tm created_tm = toUtcTime(current_t);
        settings = defaultSettings();

        *sql << "INSERT INTO mb_store (id, value, created, updated) VALUES (:id, :value, :created, :updated)",
            soci::use(id), soci::use(settings), soci::use(created_tm), soci::use(created_tm);

        m_configs = settings;
        syncDatabaseDebugLogs(m_configs);
        mApp.mailer().applySettings(m_configs);
        mApp.logger().info("Config Initialized", "Created default application settings.");
    }

    json &MbKVStore::configs()
    {
        return m_configs;
    }

    const json &MbKVStore::configs() const
    {
        return m_configs;
    }

    json MbKVStore::getScriptingValue(const std::string &key) const
    {
        if (!m_configs.contains(key))
            return {};
        if (key == "smtp" && m_configs.at(key).is_object())
        {
            const auto redacted = redactForResponse(json{{"smtp", m_configs.at(key)}});
            return redacted["smtp"];
        }
        return m_configs.at(key);
    }

    void MbKVStore::setScriptingValue(const std::string &key, const json &value)
    {
        applyPatch(json{{key, value}});
        persistConfigs();
        mApp.router().reloadCorsOrigins();
    }

    json MbKVStore::getScriptingConfigsCopy() const
    {
        return redactForResponse(m_configs);
    }

    void MbKVStore::reloadScriptingConfigs()
    {
        m_configs = readStoreRow();
        syncDatabaseDebugLogs(m_configs);
        mApp.mailer().applySettings(m_configs);
        mApp.router().reloadCorsOrigins();
    }

    std::string MbKVStore::getScriptingJson(const std::string &key) const
    {
        return getScriptingValue(key).dump();
    }

    void MbKVStore::setScriptingJson(const std::string &key, const std::string &json_value)
    {
        setScriptingValue(key, json::parse(json_value));
    }

    std::string MbKVStore::configsScriptingJson() const
    {
        return getScriptingConfigsCopy().dump();
    }

    json MbKVStore::readStoreRow()
    {
        const auto sql = mApp.db().session();
        const auto id = configRowId();
        json settings;
        *sql << "SELECT value FROM mb_store WHERE id = :id LIMIT 1", soci::use(id), soci::into(settings);
        if (sql->got_data())
            return settings;
        return json::object();
    }

    void MbKVStore::persistConfigs()
    {
        const auto sql = mApp.db().session();
        const std::time_t updated_t = time(nullptr);
        const std::tm updated_tm = toUtcTime(updated_t);
        const auto id = configRowId();
        *sql << "UPDATE mb_store SET value = :value, updated = :updated WHERE id = :id",
            soci::use(m_configs), soci::use(updated_tm), soci::use(id);
    }

    json MbKVStore::loadFromDb()
    {
        if (!m_configs.empty())
        {
            fillAppearanceDefaults(m_configs);
            return m_configs;
        }

        m_configs = readStoreRow();
        fillAppearanceDefaults(m_configs);
        return m_configs;
    }

    json MbKVStore::redactForResponse(const json &configs)
    {
        auto data = configs;
        if (data.contains("smtp") && data["smtp"].is_object())
        {
            auto &smtp = data["smtp"];
            if (smtp.contains("password") && smtp["password"].is_string()
                && !smtp["password"].get<std::string>().empty())
            {
                smtp["password"] = "********";
            }
        }
        return data;
    }

    void MbKVStore::applyPatch(const json &body)
    {
        if (m_configs.empty())
        {
            migrate();
        }

        const auto merge_scalar = [&]<typename T>(const char *key, const T& default_val) {
            if (body.contains(key))
            {
                m_configs[key] = body.value(key, default_val);
            }
        };

        merge_scalar("orgName", std::string{});
        merge_scalar("siteDomain", std::string{});
        merge_scalar("disableAdminRegistration", false);
        merge_scalar("disableSchemaMutations", false);

        if (body.contains("adminPalette"))
        {
            if (!body["adminPalette"].is_string() || !isAdminPalette(body["adminPalette"].get<std::string>()))
            {
                throw MbException(400, "adminPalette must be one of: mantis, ocean, gold, ember, slate.");
            }
            m_configs["adminPalette"] = body["adminPalette"].get<std::string>();
        }

        if (body.contains("adminDarkMode"))
        {
            if (!body["adminDarkMode"].is_boolean())
            {
                throw MbException(400, "adminDarkMode must be a boolean.");
            }
            m_configs["adminDarkMode"] = body["adminDarkMode"].get<bool>();
        }

        if (body.contains("automigrate"))
        {
            if (!body["automigrate"].is_boolean())
            {
                throw MbException(400, "automigrate must be a boolean.");
            }
            m_configs["automigrate"] = body["automigrate"].get<bool>();
            if (mApp.automigrateEnabled())
                syncMigrationSnapshot(mApp);
        }
        merge_scalar("emailVerificationRequired", false);
        merge_scalar("sessionTimeout", 24 * 60 * 60);
        merge_scalar("adminSessionTimeout", 1 * 60 * 60);
        merge_scalar("jwtEnableSetIssuer", false);
        merge_scalar("jwtEnableSetAudience", false);

        if (body.contains("maxFileSize"))
        {
            const auto size = body.value("maxFileSize", kDefaultMaxFileSize);
            if (!body["maxFileSize"].is_number_integer() || size <= 0)
            {
                throw MbException(400, "maxFileSize must be a positive integer (bytes).");
            }
            m_configs["maxFileSize"] = size;
        }

        const auto merge_positive = [&](const char *key, const char *error) {
            if (!body.contains(key))
            {
                return;
            }
            if (!body[key].is_number_integer() || body[key].get<std::int64_t>() <= 0)
            {
                throw MbException(400, error);
            }
            m_configs[key] = body[key];
        };
        merge_positive("realtimeMaxSseConnections", "realtimeMaxSseConnections must be a positive integer.");
        merge_positive("realtimeMaxWsConnections", "realtimeMaxWsConnections must be a positive integer.");
        merge_positive("realtimeMaxTopicsPerSession", "realtimeMaxTopicsPerSession must be a positive integer.");
        merge_positive("realtimeMaxOutboundMessages", "realtimeMaxOutboundMessages must be a positive integer.");
        merge_positive("realtimeMaxOutboundBytes", "realtimeMaxOutboundBytes must be a positive integer.");
        merge_positive("realtimeMaxChannelNameLength", "realtimeMaxChannelNameLength must be a positive integer.");
        merge_positive("realtimeMaxChannelPayloadBytes", "realtimeMaxChannelPayloadBytes must be a positive integer.");
        merge_positive("realtimeMaxChannels", "realtimeMaxChannels must be a positive integer.");
        merge_positive("realtimeMaxChannelSubscribers", "realtimeMaxChannelSubscribers must be a positive integer.");

        if (body.contains("logRetentionDays"))
        {
            const auto days = body.value("logRetentionDays", kDefaultLogRetentionDays);
            if (!body["logRetentionDays"].is_number_integer() || days <= 0)
            {
                throw MbException(400, "logRetentionDays must be a positive integer (days).");
            }
            m_configs["logRetentionDays"] = days;
        }

        if (body.contains("databaseDebugLogs"))
        {
            if (!body["databaseDebugLogs"].is_boolean())
            {
                throw MbException(400, "databaseDebugLogs must be a boolean.");
            }
            const bool enabled = body["databaseDebugLogs"].get<bool>();
            m_configs["databaseDebugLogs"] = enabled;
            MbLogger::setDatabaseDebugLogs(enabled);
        }

        if (body.contains("smtp") && body["smtp"].is_object())
        {
            if (!m_configs.contains("smtp") || !m_configs["smtp"].is_object())
            {
                m_configs["smtp"] = defaultSmtp();
            }

            const auto &patch_smtp = body["smtp"];
            auto &smtp = m_configs["smtp"];

            for (const auto &[key, value]: patch_smtp.items())
            {
                if (key == "password")
                {
                    if (value.is_string() && value.get<std::string>() == "********")
                    {
                        continue;
                    }
                }
                smtp[key] = value;
            }

            mApp.mailer().applySettings(m_configs);
        }

        if (body.contains("corsAllowedOrigins"))
        {
            if (!body["corsAllowedOrigins"].is_array())
            {
                throw MbException(400, "corsAllowedOrigins must be an array of origin strings.");
            }

            json validated = json::array();
            for (const auto &item : body["corsAllowedOrigins"])
            {
                if (!item.is_string())
                {
                    throw MbException(400, "corsAllowedOrigins must contain only strings.");
                }

                const auto value = trim(item.get<std::string>());
                if (value.empty())
                {
                    throw MbException(400, "corsAllowedOrigins entries must be non-empty strings.");
                }

                validated.push_back(value);
            }

            m_configs["corsAllowedOrigins"] = validated;
        }
    }

    void MbKVStore::setupConfigRoutes()
    {
        const MbMiddlewares adminAuth = {requireAdminAuth()};
        const MbMiddlewares patchMiddleware = {
            requireAdminAuth(),
            envGateMiddleware("MB_DISABLE_CONFIG_MUTATIONS", true)
        };

        mApp.router().Get(
            "/api/v1/sys/settings/config",
            [this](MbRequest &req, const MbResponse &res)
            {
                const auto settings = loadFromDb();
                if (settings.empty())
                {
                    res.sendJSON(404, {
                                     {"status", 404},
                                     {"error", "Settings object not found!"},
                                     {"data", json::object()}
                                 });
                    return;
                }

                auto data = redactForResponse(settings);
                data["mantisVersion"] = MantisBase::appVersion();
                data["automigrate"] = mApp.automigrateEnabled();

                res.sendJSON(200, {
                                 {"status", 200},
                                 {"error", ""},
                                 {"data", data}
                             });
            },
            adminAuth);

        mApp.router().Patch(
            "/api/v1/sys/settings/config",
            [this](const MbRequest &req, const MbResponse &res)
            {
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty())
                {
                    res.sendJSON(400, {
                                     {"status", 400},
                                     {"error", err},
                                     {"data", json::object()}
                                 });
                    return;
                }

                try
                {
                    applyPatch(body);
                    persistConfigs();
                    mApp.router().reloadCorsOrigins();

                    auto data = redactForResponse(m_configs);
                    data["mantisVersion"] = MantisBase::appVersion();
                    data["automigrate"] = mApp.automigrateEnabled();

                    res.sendJSON(200, {
                                     {"status", 200},
                                     {"error", ""},
                                     {"data", data}
                                 });
                }
                catch (const MbException &e)
                {
                    res.sendJSON(e.code(), {
                                     {"status", e.code()},
                                     {"error", e.what()},
                                     {"data", json::object()}
                                 });
                }
                catch (const std::exception &e)
                {
                    res.sendJSON(500, {
                                     {"status", 500},
                                     {"error", e.what()},
                                     {"data", json::object()}
                                 });
                }
            },
            patchMiddleware);

        mApp.router().Post(
            "/api/v1/sys/settings/smtp/test",
            [this](const MbRequest &req, const MbResponse &res)
            {
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty())
                {
                    res.sendJSON(400, {
                                     {"status", 400},
                                     {"error", err},
                                     {"data", json::object()}
                                 });
                    return;
                }

                if (!body.contains("email") || !body["email"].is_string())
                {
                    res.sendJSON(400, {
                                     {"status", 400},
                                     {"error", "email is required"},
                                     {"data", json::object()}
                                 });
                    return;
                }

                const auto email = trim(body["email"].get<std::string>());
                try
                {
                    mApp.mailer().sendTest(email);
                    res.sendJSON(200, {
                                     {"status", 200},
                                     {"error", ""},
                                     {"data", {
                                         {"to", email},
                                         {"subject", "MantisBase: Hey, it works!"},
                                         {"message", "If you are seeing this, the SMTP Settings are OK!"}
                                     }}
                                 });
                }
                catch (const MbException &e)
                {
                    res.sendJSON(e.code(), {
                                     {"status", e.code()},
                                     {"error", e.what()},
                                     {"data", json::object()}
                                 });
                }
                catch (const std::exception &e)
                {
                    res.sendJSON(500, {
                                     {"status", 500},
                                     {"error", e.what()},
                                     {"data", json::object()}
                                 });
                }
            },
            adminAuth);
    }
} // mb
