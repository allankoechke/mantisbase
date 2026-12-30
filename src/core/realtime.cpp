#include "../../include/mantisbase/core/realtime.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/core/exceptions.h"
#include "../../include/mantisbase/core/database.h"
#include "../../include/mantisbase/core/metrics.h"
#include "../../include/mantisbase/core/models/entity.h"
#include "../../include/mantisbase/core/router.h"
#include "../../include/mantisbase/core/sse.h"
#include "../../include/mantisbase/utils/soci_wrappers.h"
#include "../../include/mantisbase/utils/utils.h"

#include <chrono>
#include <cstdlib>
#include <sstream>
#include <thread>

#include <soci/soci.h>
#include "soci/sqlite3/soci-sqlite3.h"

namespace {
    bool isRowObject(const mb::json &value) {
        return value.is_object() && !value.empty();
    }

    struct ParsedJson {
        mb::json value = nullptr;
        bool ok = true;
    };

    ParsedJson parseOptionalJson(const std::string &raw) {
        auto [parsed, err] = mb::tryParseJsonStr(raw);
        if (!err.empty()) {
            return {nullptr, false};
        }
        return {std::move(parsed), true};
    }

    std::string optionalText(const soci::row &row, const std::size_t index) {
        if (row.get_indicator(index) == soci::i_null) {
            return {};
        }
        return row.get<std::string>(index);
    }
}

mb::MbRealtimeDB::MbRealtimeDB(const MantisBase &app)
    : MbAppMixin(app) {}

mb::MbRealtimeDB::~MbRealtimeDB() = default;

bool mb::MbRealtimeDB::init() const {
    try {
        const auto &sql = mbApp().db().session();

        // Create rt changelog table in the AUDIT database
        if (sql->get_backend_name() == "sqlite3") {
            *sql << R"(
            CREATE TABLE IF NOT EXISTS mb_change_log (
                id          INTEGER PRIMARY KEY AUTOINCREMENT,
                timestamp   DATETIME DEFAULT CURRENT_TIMESTAMP,
                type        TEXT NOT NULL,
                entity      TEXT NOT NULL,
                row_id      TEXT NOT NULL,
                old_data    TEXT,
                new_data    TEXT,
                changed_cols TEXT
            )
            )";
        }

#if MB_HAS_POSTGRESQL
        else {
            *sql << R"(
            CREATE TABLE IF NOT EXISTS mb_change_log (
                id          SERIAL PRIMARY KEY,
                timestamp   TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                type        TEXT NOT NULL,
                entity      TEXT NOT NULL,
                row_id      TEXT NOT NULL,
                old_data    TEXT,
                new_data    TEXT,
                changed_cols TEXT
            )
            )";
        }
#endif

        // Create indexes on the audit database
        *sql << "CREATE INDEX IF NOT EXISTS idx_change_log_timestamp ON mb_change_log(timestamp)";
        *sql << "CREATE INDEX IF NOT EXISTS idx_change_log_type ON mb_change_log(type)";
        *sql << "CREATE INDEX IF NOT EXISTS idx_change_log_entity ON mb_change_log(entity)";
        *sql << "CREATE INDEX IF NOT EXISTS idx_change_log_row_id ON mb_change_log(row_id)";

        ensureChangeLogColumns(*sql);

#if MB_HAS_POSTGRESQL
        // For PostgreSQL, create the hook function
        if (sql->get_backend_name() == "postgresql") {
            createNotifyFunction(mbApp(), *sql);
        }
#endif

        // Existing SQLite databases keep the previous full-row triggers until
        // they are dropped and recreated. Reinstall so upgrades write compact rows.
        if (sql->get_backend_name() == "sqlite3") {
            reinstallSqliteHooks();
        }

        return true;
    } catch (std::exception &e) {
        mbApp().logger().critical("MbDatabase", e.what());
    }

    return false;
}

void mb::MbRealtimeDB::addDbHooks(const std::string &entity_name) const {
    if (!mbApp().hasEntity(entity_name)) {
        throw MbException(400,
                              std::format("Expected a valid existing entity name, but `{}` was given instead.",
                                          entity_name));
    }

    // Get entity object
    const auto entity = mbApp().entity(entity_name);
    addDbHooks(entity);
}

void mb::MbRealtimeDB::addDbHooks(const MbEntity &entity) const {
    // Get session instance
    const auto &sql = mbApp().db().session();
    addDbHooks(entity, sql);
}

void mb::MbRealtimeDB::addDbHooks(const MbEntity &entity, const std::shared_ptr<soci::session> &sess) {
    entity.mbApp().logger().debug("Realtime Mgr", std::format("Creating Db Hooks on `{}`", entity.name()));

    // Validate up front: the entity name is interpolated into trigger DDL below.
    const auto entity_name = sqlIdentifier(entity.name());

    // First drop any existing hooks
    dropDbHooks(entity_name, sess);

    if (const auto db_type = sess->get_backend_name(); db_type == "sqlite3") {
        const auto field_names = buildFieldNameArray(entity);
        const auto changed_cols = buildUpdateChangedCols(entity);

        // Compact log rows: primary key plus changed column names. The worker
        // loads the public row later if a subscriber is listening.
        *sess << std::format(
            "CREATE TRIGGER mb_{0}_insert_trigger AFTER INSERT ON {0} "
            "\n\tBEGIN "
            "\n\t\tINSERT INTO mb_change_log(type, entity, row_id, changed_cols) "
            "\n\t\tVALUES ('INSERT', '{0}', NEW.id, {1}); "
            "\n\tEND;", entity_name, field_names);

        *sess << std::format(
            "CREATE TRIGGER mb_{0}_update_trigger AFTER UPDATE ON {0} "
            "\n\tBEGIN "
            "\n\t\tINSERT INTO mb_change_log(type, entity, row_id, changed_cols) "
            "\n\t\tVALUES ('UPDATE', '{0}', NEW.id, {1}); "
            "\n\tEND;", entity_name, changed_cols);

        *sess << std::format(
            "CREATE TRIGGER mb_{0}_delete_trigger AFTER DELETE ON {0} "
            "\n\tBEGIN "
            "\n\t\tINSERT INTO mb_change_log(type, entity, row_id, changed_cols) "
            "\n\t\tVALUES ('DELETE', '{0}', OLD.id, {1}); "
            "\n\tEND;", entity_name, field_names);
    }

#if MB_HAS_POSTGRESQL
    else if (db_type == "postgresql") {
        // Create INSERT trigger
        *sess << std::format(R"(
            CREATE TRIGGER mb_{0}_insert_notify
            AFTER INSERT ON {0}
            FOR EACH ROW
            EXECUTE FUNCTION mb_notify_changes()
        )", entity_name);

        // Create UPDATE trigger
        *sess << std::format(R"(
            CREATE TRIGGER mb_{0}_update_notify
            AFTER UPDATE ON {0}
            FOR EACH ROW
            EXECUTE FUNCTION mb_notify_changes()
        )", entity_name);

        // Create DELETE trigger
        *sess << std::format(R"(
            CREATE TRIGGER mb_{0}_delete_notify
            AFTER DELETE ON {0}
            FOR EACH ROW
            EXECUTE FUNCTION mb_notify_changes()
        )", entity_name);
    }
#endif

    else
        throw MbException(400,
                              std::format("Realtime Mgr: Database Hooks not implemented for db type `{}`", db_type));
}

void mb::MbRealtimeDB::dropDbHooks(const std::string &entity_name) const {
    const auto& sql = mbApp().db().session();
    dropDbHooks(entity_name, sql);
}

void mb::MbRealtimeDB::dropDbHooks(const std::string &entity_name, const std::shared_ptr<soci::session> &sess) {
    if (!MbEntitySchema::isValidEntityName(entity_name)) {
        throw MbException(400, "Invalid Entity name.");
    }

    if (const auto db_type = sess->get_backend_name(); db_type == "sqlite3") {
        *sess << std::format("DROP TRIGGER IF EXISTS mb_{}_insert_trigger",
                             entity_name);
        *sess << std::format("DROP TRIGGER IF EXISTS mb_{}_update_trigger",
                             entity_name);
        *sess << std::format("DROP TRIGGER IF EXISTS mb_{}_delete_trigger",
                             entity_name);
    }
#if MB_HAS_POSTGRESQL
    else if (db_type == "postgresql") {
        *sess << std::format("DROP TRIGGER IF EXISTS mb_{0}_insert_notify ON {0}",
                             entity_name);
        *sess << std::format("DROP TRIGGER IF EXISTS mb_{0}_update_notify ON {0}",
                             entity_name);
        *sess << std::format("DROP TRIGGER IF EXISTS mb_{0}_delete_notify ON {0}",
                             entity_name);
    }
#endif

    else
        throw MbException(400,
                              std::format("Realtime Mgr: Dropping database hooks not implemented for db type `{}`",
                                          db_type));
}

void mb::MbRealtimeDB::runWorker(const RtCallback &callback) {
    if (!m_rtDbWorker) {
        m_rtDbWorker = std::make_unique<MbRtDbWorker>(mbApp());
        m_rtDbWorker->addCallback(callback);
    }
}

void mb::MbRealtimeDB::stopWorker() const {
    if (m_rtDbWorker) {
        m_rtDbWorker->stopWorker();
    }
}

void mb::MbRealtimeDB::restartWorker() const {
    if (m_rtDbWorker) {
        m_rtDbWorker->restartWorker();
    }
}

void mb::MbRealtimeDB::notifyChange() const {
    // No-op until the worker is started (e.g. during bootstrap or when the
    // server isn't serving). The worker signals itself; this is the push from
    // the write path.
    if (m_rtDbWorker) {
        m_rtDbWorker->notify();
    }
}

#if MB_HAS_POSTGRESQL
void mb::MbRealtimeDB::createNotifyFunction(const MantisBase& app, soci::session &sql) {
    sql << R"(
            CREATE OR REPLACE FUNCTION mb_notify_changes()
            RETURNS TRIGGER AS $$
            DECLARE
                notification json;
                old_json json;
                new_json json;
            BEGIN
                -- Build row JSON and strip password. Other hidden fields are
                -- removed before the change is broadcast to clients.
                IF (TG_OP = 'DELETE') THEN
                    old_json = row_to_json(OLD);
                    old_json = (SELECT json_object_agg(key, value) FROM json_each(old_json) WHERE key != 'password');
                    notification = json_build_object(
                        'timestamp', EXTRACT(EPOCH FROM NOW())::bigint,
                        'type', TG_OP,
                        'entity', TG_TABLE_NAME,
                        'row_id', OLD.id::text,
                        'old_data', old_json,
                        'new_data', NULL
                    );
                ELSE
                    new_json = row_to_json(NEW);
                    new_json = (SELECT json_object_agg(key, value) FROM json_each(new_json) WHERE key != 'password');
                    IF TG_OP = 'UPDATE' THEN
                        old_json = row_to_json(OLD);
                        old_json = (SELECT json_object_agg(key, value) FROM json_each(old_json) WHERE key != 'password');
                    END IF;
                    notification = json_build_object(
                        'timestamp', EXTRACT(EPOCH FROM NOW())::bigint,
                        'type', TG_OP,
                        'entity', TG_TABLE_NAME,
                        'row_id', NEW.id::text,
                        'old_data', CASE WHEN TG_OP = 'UPDATE' THEN old_json ELSE NULL END,
                        'new_data', new_json
                    );
                END IF;

                -- NOTIFY payloads must stay under 8000 bytes. Oversized rows
                -- are sent as a reference and reloaded by the worker.
                IF octet_length(notification::text) >= 8000 THEN
                    notification = json_build_object(
                        'timestamp', EXTRACT(EPOCH FROM NOW())::bigint,
                        'type', TG_OP,
                        'entity', TG_TABLE_NAME,
                        'row_id', notification->>'row_id',
                        'old_data', NULL,
                        'new_data', NULL,
                        'truncated', true
                    );
                END IF;

                -- Send notification
                PERFORM pg_notify('mb_db_changes', notification::text);

                IF TG_OP = 'DELETE' THEN
                    RETURN OLD;
                ELSE
                    RETURN NEW;
                END IF;
            END;
            $$ LANGUAGE plpgsql;
        )";

    app.logger().debug("PSQL RTdb",
                   "Created notification function 'mb_notify_changes'");
}
#endif

std::string mb::MbRealtimeDB::buildFieldNameArray(const MbEntity &entity) {
    std::stringstream ss;
    ss << "json_array(";
    bool first = true;
    for (const auto &field: entity.fields()) {
        if (MbEntity::fieldIsOmittedFromRealtime(field))
            continue;

        auto name = sqlIdentifier(field["name"].get<std::string>());
        if (!first)
            ss << ", ";
        ss << "'" << name << "'";
        first = false;
    }
    ss << ")";
    return ss.str();
}

std::string mb::MbRealtimeDB::buildUpdateChangedCols(const MbEntity &entity) {
    std::stringstream ss;
    ss << "(SELECT json_group_array(col) FROM (";
    bool first = true;
    for (const auto &field: entity.fields()) {
        if (MbEntity::fieldIsOmittedFromRealtime(field))
            continue;

        auto name = sqlIdentifier(field["name"].get<std::string>());
        if (!first)
            ss << " UNION ALL ";
        ss << "SELECT '" << name << "' AS col WHERE OLD." << name << " IS NOT NEW." << name;
        first = false;
    }
    if (first)
        return "'[]'";
    ss << "))";
    return ss.str();
}

void mb::MbRealtimeDB::ensureChangeLogColumns(soci::session &sql) const {
    bool has_changed_cols = false;
    if (sql.get_backend_name() == "sqlite3") {
        const soci::rowset<soci::row> cols = (sql.prepare << "PRAGMA table_info(mb_change_log)");
        for (const auto &col: cols) {
            if (col.get<std::string>(1) == "changed_cols")
                has_changed_cols = true;
        }
    }
#if MB_HAS_POSTGRESQL
    else if (sql.get_backend_name() == "postgresql") {
        int count = 0;
        sql << "SELECT COUNT(*) FROM information_schema.columns "
               "WHERE table_schema = 'public' AND table_name = 'mb_change_log' "
               "AND column_name = 'changed_cols'",
                soci::into(count);
        has_changed_cols = count > 0;
    }
#endif
    if (!has_changed_cols) {
        sql << "ALTER TABLE mb_change_log ADD COLUMN changed_cols TEXT";
    }
}

void mb::MbRealtimeDB::reinstallSqliteHooks() const {
    const auto sql = mbApp().db().session();
    const soci::rowset<soci::row> rows = (sql->prepare << "SELECT schema FROM mb_tables");
    for (const auto &row: rows) {
        json schema = row.get<nlohmann::json>("schema");
        if (schema.value("type", "") == "view")
            continue;
        addDbHooks(MbEntity{mbApp(), schema}, sql);
    }
}

mb::MbRtDbWorker::MbRtDbWorker(const MantisBase &app)
    : mApp(app), m_running(true) {
    m_db_type = mApp.dbType();
    if (m_db_type == "sqlite3") {
        if (!initSQLite())
            throw MbException(500, "Worker: SQLite db instantiation failed!");

        mApp.logger().debug("SQLite RTdb",
                       std::format("DB Connection should be active: {}", (isDbRunning() ? "true" : "false")));
    }

#if MB_HAS_POSTGRESQL
    else if (m_db_type == "postgresql") {
        if (!initPSQL())
            throw MbException(500, "Worker: PostgreSQL db instantiation failed!");

        mApp.logger().debug("PSQL RTdb",
                       std::format("DB Connection should be active: {}", (isDbRunning() ? "true" : "false")));
    }
#endif
    else {
        throw MbException(500, std::format("Worker: Database type `{}` is not supported!", m_db_type));
    }

    // Setup the thread only after database has been fully initialized
    th = std::thread(&MbRtDbWorker::run, this);
}

mb::MbRtDbWorker::~MbRtDbWorker() {
    stopWorker();
}

bool mb::MbRtDbWorker::isDbRunning() const {
    if (m_db_type == "sqlite3") return sql_ro && sql_ro->is_connected();
#if MB_HAS_POSTGRESQL
    if (m_db_type == "postgresql")
        return psql && PQstatus(psql.get()) == CONNECTION_OK;
#endif
    return false;
}

void mb::MbRtDbWorker::addCallback(const RtCallback &cb) {
    m_callback = cb;
}

void mb::MbRtDbWorker::stopWorker() {
    m_running.store(false);
    cv.notify_all();

    if (th.joinable())
        th.join();

    // Close audit session and drop the handle so Windows can rename/delete
    // mantis.db (sharing violation while any SQLite connection remains open).
    if (sql_ro) {
        if (sql_ro->is_connected()) {
            sql_ro->close();
        }
        sql_ro.reset();
    }

#if MB_HAS_POSTGRESQL
    if (psql) {
        // PQfinish(m_pgConn);
        // m_pgConn = nullptr;
        psql.reset();
    }
#endif
}

void mb::MbRtDbWorker::restartWorker() {
    stopWorker();

    m_running.store(true);
    m_notified = false;

    if (m_db_type == "sqlite3") {
        if (!initSQLite())
            throw MbException(500, "Worker: SQLite db restart failed!");
    }
#if MB_HAS_POSTGRESQL
    else if (m_db_type == "postgresql") {
        if (!initPSQL())
            throw MbException(500, "Worker: PostgreSQL db restart failed!");
    }
#endif
    else {
        throw MbException(500, std::format("Worker: Database type `{}` is not supported!", m_db_type));
    }

    th = std::thread(&MbRtDbWorker::run, this);
}

void mb::MbRtDbWorker::run() {
    if (!isDbRunning()) {
        throw MbException(500, "Worker: Database is not running!");
    }

    if (m_db_type == "sqlite3")
        runSQlite();

#if MB_HAS_POSTGRESQL
    else if (m_db_type == "postgresql")
        runPostgreSQL();
#endif

    else
        mApp.logger().critical("RTDb Worker", std::format("Unsupported database type `{}`", m_db_type));
}

void mb::MbRtDbWorker::runSQlite() {
    // Push-based delivery: sleep until the write path signals a change (see
    // notify()), with a periodic fallback tick as a safety net for writes made
    // outside the CRUD layer (e.g. scripting or migrations). This replaces the
    // old adaptive busy-poll (100ms..5s), so idle load is a single query every
    // few seconds and app-layer writes are delivered with near-zero latency.
    constexpr auto kFallbackInterval = std::chrono::seconds(2);
    constexpr int kBatchSize = 100;
    constexpr int kPruneThreshold = 500;

    // Skip rows that already exist at worker start. Autoincrement ids stay
    // ordered even when several writes share one CURRENT_TIMESTAMP second.
    if (last_id < 0 && sql_ro) {
        int max_id = 0;
        soci::indicator ind = soci::i_null;
        *sql_ro << "SELECT MAX(id) FROM mb_change_log", soci::into(max_id, ind);
        last_id = (ind == soci::i_ok) ? max_id : 0;
        m_lastPrunedId = last_id;
    }

    while (m_running.load()) {
        {
            std::unique_lock lock(mtx);
            cv.wait_for(lock, kFallbackInterval, [this] {
                return !m_running.load() || m_notified;
            });
            m_notified = false;
        }

        if (!m_running.load()) break;

        sampleChangeLogRows();

        // Drain all pending change rows before sleeping again, so a burst of
        // writes is delivered promptly rather than one batch per wake-up.
        try {
            while (m_running.load()) {
                soci::rowset<soci::row> row_set =
                    (sql_ro->prepare <<
                     "SELECT id, timestamp, type, entity, row_id, old_data, new_data, changed_cols from mb_change_log "
                     "WHERE id > :last_id ORDER BY id ASC LIMIT 100",
                     soci::use(last_id));

                json res = json::array();
                size_t batch_rows = 0;
                int batch_last_id = last_id;

                for (const auto &row: row_set) {
                    ++batch_rows;
                    const int change_id = row.get<int>(0);
                    batch_last_id = change_id;
                    const auto entity = row.get<std::string>(3);
                    const auto old_data = optionalText(row, 5);
                    const auto new_data = optionalText(row, 6);
                    const auto changed_cols = optionalText(row, 7);

                    const auto od = parseOptionalJson(old_data);
                    const auto nd = parseOptionalJson(new_data);
                    const auto cols = parseOptionalJson(changed_cols);
                    if (!od.ok || !nd.ok || !cols.ok) {
                        mApp.logger().warn(
                            "RTDb Worker",
                            "Skipping malformed change-log JSON",
                            std::format("id={} entity={}", change_id, entity));
                        continue;
                    }

                    json event = {
                        {"id", change_id},
                        {"timestamp", tmToStr(row.get<std::tm>(1))},
                        {"type", row.get<std::string>(2)},
                        {"entity", entity},
                        {"row_id", row.get<std::string>(4)},
                        {"old_data", isRowObject(od.value) ? od.value : nullptr},
                        {"new_data", isRowObject(nd.value) ? nd.value : nullptr},
                        {"changed_cols", cols.value.is_array() ? cols.value : json(nullptr)},
                    };
                    hydrateSqliteChange(event);
                    res.push_back(std::move(event));
                }

                if (batch_rows == 0) break; // fully drained

                // Advance past every row in the batch, including skipped payloads,
                // so a corrupt row cannot stall the worker.
                last_id = batch_last_id;

                if (!res.empty() && m_callback)
                    m_callback(res);

                // Prune consumed rows to keep mb_change_log bounded. This worker
                // is the sole consumer and does not replay history to new
                // subscribers, so rows with id <= last_id have been broadcast
                // and are safe to delete. Batch the deletes.
                if (last_id - m_lastPrunedId >= kPruneThreshold)
                    pruneChangeLog(last_id);

                if (batch_rows < static_cast<size_t>(kBatchSize))
                    break; // partial batch => nothing more to read for now
            }
        } catch (std::exception &e) {
            mApp.logger().critical("RTDb Worker", "Realtime Db Worker Error", e.what());
        }
    }

    // Best-effort final prune of everything consumed before the worker exits.
    if (last_id > m_lastPrunedId)
        pruneChangeLog(last_id);
}

void mb::MbRtDbWorker::notify() {
    {
        std::lock_guard lock(mtx);
        m_notified = true;
    }
    cv.notify_one();
}

void mb::MbRtDbWorker::sampleChangeLogRows() {
    try {
        if (m_db_type == "sqlite3" && sql_ro) {
            int count = 0;
            *sql_ro << "SELECT COUNT(*) FROM mb_change_log", soci::into(count);
            metricsSetChangeLogRows(count);
            return;
        }
#if MB_HAS_POSTGRESQL
        if (m_db_type == "postgresql" && psql) {
            PGresult *res = PQexec(psql.get(), "SELECT COUNT(*) FROM mb_change_log");
            if (res != nullptr && PQresultStatus(res) == PGRES_TUPLES_OK && PQntuples(res) == 1) {
                const char *value = PQgetvalue(res, 0, 0);
                if (value != nullptr)
                    metricsSetChangeLogRows(std::atoll(value));
            }
            PQclear(res);
        }
#endif
    } catch (const std::exception &) {
    }
}

bool mb::MbRtDbWorker::hasEntitySubscribers(const std::string &entity, const std::string &row_id) const {
    try {
        return mApp.router().sseMgr().hub().hasEntitySubscribers(entity, row_id);
    } catch (const std::exception &) {
        // Fail open so a hub lookup error cannot drop a live payload.
        return true;
    }
}

mb::json mb::MbRtDbWorker::loadPublicRow(const std::string &entity, const std::string &row_id) const {
    const bool pooled = m_db_type == "postgresql";
    if (entity.empty() || row_id.empty() || !mApp.hasEntity(entity) || (!pooled && !sql_ro)) {
        return nullptr;
    }

    try {
        const auto table = sqlIdentifier(entity);
        const auto lease = pooled ? mApp.db().session() : nullptr;
        soci::session &conn = pooled ? *lease : *sql_ro;
        soci::row data_row;
        conn << std::format("SELECT * FROM {} WHERE id = :id", table),
                soci::use(row_id), soci::into(data_row);
        if (!conn.got_data()) {
            return nullptr;
        }

        auto record_entity = mApp.entity(entity);
        auto record = sociRow2Json(mApp.dbType(), data_row, record_entity.fields());
        for (const auto &field: record_entity.fields()) {
            if (!MbEntity::fieldIsOmittedFromRealtime(field))
                continue;
            if (field.contains("name") && field["name"].is_string())
                record.erase(field["name"].get<std::string>());
        }
        record.erase("password");
        return record;
    } catch (const std::exception &e) {
        mApp.logger().warn("RTDb Worker", "Failed to load change-log row", e.what());
        return nullptr;
    }
}

void mb::MbRtDbWorker::hydrateSqliteChange(mb::json &event) const {
    if (isRowObject(event.value("new_data", json(nullptr)))
        || isRowObject(event.value("old_data", json(nullptr)))) {
        return; // Legacy full-row payload already stored in the log.
    }

    auto type = event.value("type", std::string{});
    toLowerCase(type);
    if (type == "delete") {
        return; // Client delete events carry a null body.
    }
    if (type != "insert" && type != "update") {
        return;
    }

    const auto entity = event.value("entity", std::string{});
    const auto row_id = event.value("row_id", std::string{});
    if (!hasEntitySubscribers(entity, row_id)) {
        return;
    }

    event["new_data"] = loadPublicRow(entity, row_id);
}

void mb::MbRtDbWorker::pruneChangeLog(const int up_to_id) {
    // The change-log connection (sql_ro) is read-only, so acquire a writable
    // session from the main pool for the delete. The pk index on `id` makes
    // this a cheap range delete, and WAL lets it run alongside that reader.
    try {
        const auto write_sql = mApp.db().session();
        *write_sql << "DELETE FROM mb_change_log WHERE id <= :id", soci::use(up_to_id);
        m_lastPrunedId = up_to_id;
    } catch (const std::exception &e) {
        mApp.logger().warn("RTDb Worker", "Change log prune failed", e.what());
    }
}

#if MB_HAS_POSTGRESQL
void mb::MbRtDbWorker::runPostgreSQL() {
    constexpr auto kWait = std::chrono::milliseconds(250);
    constexpr auto kReconnectWait = std::chrono::seconds(5);

    while (m_running.load()) {
        {
            std::unique_lock lock(mtx);
            cv.wait_for(lock, kWait, [this] {
                return !m_running.load();
            });
        }

        if (!m_running.load()) break;

        try {
            sampleChangeLogRows();

            if (!psql || PQstatus(psql.get()) != CONNECTION_OK) {
                mApp.logger().warn("PSQL RTDb Worker", "Connection lost, reconnecting...");
                psql.reset();
                if (!m_running.load()) break;
                if (!initPSQL()) {
                    mApp.logger().critical("PSQL RTDb Worker",
                                       "Reconnection failed, waiting before retry");
                    std::unique_lock lock(mtx);
                    cv.wait_for(lock, kReconnectWait, [this] {
                        return !m_running.load();
                    });
                }
                continue;
            }

            const int sock = PQsocket(psql.get());
            if (sock < 0) {
                continue;
            }

            fd_set input_mask;
            FD_ZERO(&input_mask);
            FD_SET(sock, &input_mask);

            struct timeval timeout{};
            timeout.tv_sec = 0;
            timeout.tv_usec = 250000;

            const int result = select(sock + 1, &input_mask, nullptr, nullptr, &timeout);

            if (!m_running.load()) break;

            if (result < 0) {
                mApp.logger().critical("PSQL RTDb Worker", "PostgreSQL select() failed");
                break;
            }

            // Notifications read by sampleChangeLogRows() are already queued
            // inside libpq, so drain them even when the socket is idle.
            if (result > 0 && PQconsumeInput(psql.get()) == 0) {
                continue;
            }

            PGnotify *notify = nullptr;
            while ((notify = PQnotifies(psql.get())) != nullptr) {
                if (!m_running.load()) {
                    PQfreemem(notify);
                    break;
                }

                try {
                    json notification = json::parse(notify->extra);
                    if (notification.is_object() && notification.contains("truncated")) {
                        notification.erase("truncated");
                        hydrateSqliteChange(notification);
                    }

                    mApp.logger().debug("PSQL RTDb Worker",
                                    std::format("Received notification: {}", notification.dump()));

                    if (m_callback) {
                        json arr = json::array();
                        arr.push_back(notification);
                        m_callback(arr);
                    }
                } catch (const std::exception &e) {
                    mApp.logger().warn("PSQL RTDb Worker",
                                       "Skipping malformed change notification",
                                       e.what());
                }

                PQfreemem(notify);
            }

            while (!m_running.load() && (notify = PQnotifies(psql.get())) != nullptr) {
                PQfreemem(notify);
            }
        } catch (std::exception &e) {
            mApp.logger().critical("PSQL RTDb Worker",
                "Realtime Db Worker Error",
                e.what());
        }
    }
}
#endif

bool mb::MbRtDbWorker::initSQLite() {
    // Connect to main db
    auto audit_db_path = joinPaths(mApp.dataDir(), "mantis.db").string();

    try {
        // Read-only change-log connection. Private cache + WAL lets it read the
        // latest committed snapshot alongside the writable pool; shared_cache is
        // intentionally not enabled (legacy, discouraged with WAL).
        auto sqlite_conn_str = std::format(
            "db={} timeout=30 mode=ro synchronous=normal", audit_db_path);

        sql_ro = std::make_unique<soci::session>(soci::sqlite3, sqlite_conn_str);

        // Enable WAL mode for better concurrency
        *sql_ro << "PRAGMA journal_mode=WAL";
        *sql_ro << "PRAGMA synchronous=NORMAL";
        return true;
    } catch (std::exception &e) {
        mApp.logger().critical(
            "RTDb Worker",
            "Failed to connect to mantis.db database for auditing",
            e.what()
        );
    }

    return false;
}

#if MB_HAS_POSTGRESQL
bool mb::MbRtDbWorker::initPSQL() {
    const auto &conn_str = mApp.db().connectionStr();
    // Create PSQL object ...
    psql = std::unique_ptr<PGconn, decltype(&PQfinish)>(PQconnectdb(conn_str.c_str()), &PQfinish);

    if (PQstatus(psql.get()) != CONNECTION_OK) {
        mApp.logger().critical("PSQL Notify Worker",
            "Connection failed",
                           std::format("{}", PQerrorMessage(psql.get())));
        // PQfinish(psql.get());
        psql.reset();
        return false;
    }

    // Subscribe to the notification channel
    PGresult *res = PQexec(psql.get(), "LISTEN mb_db_changes");

    if (PQresultStatus(res) != PGRES_COMMAND_OK) {
        mApp.logger().critical("PSQL Notify Worker",
            "PSQL LISTEN failed",
                           std::format("{}", PQerrorMessage(psql.get())));
        PQclear(res);
        // PQfinish(m_pgConn);
        psql.reset();
        return false;
    }

    PQclear(res);
    mApp.logger().debug("PSQL Notify Worker",
                   "Connected and listening on channel 'mb_db_changes'");
    return true;
}
#endif

namespace {
    mb::json channelJsonOrThrow(const mb::ChannelOpResult &result) {
        if (!result.ok) {
            throw mb::MbException(result.status, result.error);
        }
        return result.data;
    }
}

mb::json mb::MbRealtimeDB::createChannel(const json &body, const json &opts) const {
    return channelJsonOrThrow(mbApp().router().sseMgr().hub().createChannelForCaller(body, opts));
}

mb::json mb::MbRealtimeDB::publishChannel(const std::string &name, const json &payload, const json &opts) const {
    return channelJsonOrThrow(mbApp().router().sseMgr().hub().publishChannelForCaller(name, payload, opts));
}

mb::json mb::MbRealtimeDB::deleteChannel(const std::string &name, const json &opts) const {
    return channelJsonOrThrow(mbApp().router().sseMgr().hub().deleteChannelForCaller(name, opts));
}

#ifdef MB_SCRIPTING_ENABLED
namespace {
    mb::MbScriptJson channelResultOrThrow(const mb::ChannelOpResult &result) {
        return mb::MbScriptJson(channelJsonOrThrow(result));
    }
}

mb::MbScriptJson mb::MbRealtimeDB::createChannelJs(const MbScriptJson &body) const {
    return channelResultOrThrow(mbApp().router().sseMgr().hub().createChannelForCaller(body.value));
}

mb::MbScriptJson mb::MbRealtimeDB::publishChannelJs(const std::string &name, const MbScriptJson &payload) const {
    return channelResultOrThrow(mbApp().router().sseMgr().hub().publishChannelForCaller(name, payload.value));
}

mb::MbScriptJson mb::MbRealtimeDB::deleteChannelJs(const std::string &name) const {
    return channelResultOrThrow(mbApp().router().sseMgr().hub().deleteChannelForCaller(name));
}
#endif
