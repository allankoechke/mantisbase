/**
 * @file realtime.h
 * @brief Realtime database change detection for SQLite and PostgreSQL.
 *
 * Provides live change notifications for entity tables so that SSE, WebSocket,
 * and other consumers can broadcast insert, update, and delete events. Supported backends:
 * - **SQLite**: entity triggers write `mb_change_log`; the worker drains that log
 *   (woken by @ref MbRealtimeDB::notifyChange, with a fallback tick).
 * - **PostgreSQL**: LISTEN/NOTIFY with triggers.
 *
 * Used with sse.h and ws.h to power `/api/v1/realtime` and `/api/v1/realtime/ws`.
 * @see sse.h
 * @see ws.h
 */

#ifndef MANTISBASE_REALTIME_H
#define MANTISBASE_REALTIME_H

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "mantisbase/mantis.h"
#include "nlohmann/json.hpp"
#ifdef MB_SCRIPTING_ENABLED
#include "mantisbase/scripting/script_json.h"
#endif

#if MB_HAS_POSTGRESQL
#include <soci/postgresql/soci-postgresql.h>
#include <libpq-fe.h>
#endif

namespace soci {
    class session;
}

namespace mb {
    // Forward declarations
    class MantisBase;
    class MbEntity;
    class MbRtDbWorker;

    using json = nlohmann::json;

    /** Callback invoked with a batch of change events (each event is a JSON object). */
    using RtCallback = std::function<void(const json &)>;

    /**
     * Realtime database change detection and notification.
     * Initializes DB-specific hooks (SQLite change-log triggers, PostgreSQL
     * LISTEN/NOTIFY) and runs a worker that invokes the registered callback
     * with change events.
     */
    class MANTISBASE_API MbRealtimeDB: public MbAppMixin {
    public:
        /** @param app Owning application (used for db access/config). Stored by reference. */
        explicit MbRealtimeDB(const MantisBase &app);

        /**
         * Defined in the library. The implicit destructor would be emitted in
         * every consumer and would need MbRtDbWorker, which is not exported.
         */
        ~MbRealtimeDB();

        /** Initialize realtime for the current database backend. Must be called after DB is ready. */
        [[nodiscard]] bool init() const;

        /** Register change hooks for an entity by name. */
        void addDbHooks(const std::string &entity_name) const;

        /** Register change hooks for an entity. */
        void addDbHooks(const MbEntity &entity) const;

        /** Register change hooks for an entity on a given session (static, for schema creation). */
        static void addDbHooks(const MbEntity &entity, const std::shared_ptr<soci::session> &sess);

        /** Remove change hooks for an entity by name. */
        void dropDbHooks(const std::string &entity_name) const;

        /** Remove change hooks for an entity on a given session (static). */
        static void dropDbHooks(const std::string &entity_name, const std::shared_ptr<soci::session> &sess);

        /** Start the realtime worker; callback receives change events. */
        void runWorker(const RtCallback &callback);

        /** Stop the realtime worker. */
        void stopWorker() const;

        /**
         * Re-open the worker DB connection and start the worker thread again.
         * No-op if the worker was never created. Used by tests that briefly
         * release SQLite file handles (e.g. Windows rename of mantis.db).
         */
        void restartWorker() const;

        /**
         * Wake the worker to drain change events immediately (push, not poll).
         * Called by the write path after a mutation commits. No-op if the worker
         * is not running. Thread-safe.
         */
        void notifyChange() const;

        /**
         * Create, publish, or delete a user channel as an in-process caller.
         * Optional @p opts may set `owner_entity` and `owner_id`. Throws
         * @ref MbException when the hub rejects the call.
         */
        [[nodiscard]] json createChannel(const json &body, const json &opts = json::object()) const;
        [[nodiscard]] json publishChannel(const std::string &name, const json &payload,
                                          const json &opts = json::object()) const;
        [[nodiscard]] json deleteChannel(const std::string &name, const json &opts = json::object()) const;

#ifdef MB_SCRIPTING_ENABLED
        [[nodiscard]] MbScriptJson createChannelJs(const MbScriptJson &body) const;
        [[nodiscard]] MbScriptJson publishChannelJs(const std::string &name, const MbScriptJson &payload) const;
        [[nodiscard]] MbScriptJson deleteChannelJs(const std::string &name) const;
#endif

    private:
#if MB_HAS_POSTGRESQL
        // Create the notification trigger function
        static void createNotifyFunction(const MantisBase& app, soci::session &sql);
#endif

        static std::string buildFieldNameArray(const MbEntity &entity);
        static std::string buildUpdateChangedCols(const MbEntity &entity);
        void ensureChangeLogColumns(soci::session &sql) const;
        void reinstallSqliteHooks() const;

        std::unique_ptr<MbRtDbWorker> m_rtDbWorker;
    };

    /** Internal worker that drains SQLite `mb_change_log` or listens (PostgreSQL) for DB changes. */
    class MbRtDbWorker {
    public:
        /** @param app Owning application (used for db access/config). Stored by reference. */
        explicit MbRtDbWorker(const MantisBase &app);

        ~MbRtDbWorker();

        [[nodiscard]] bool isDbRunning() const;

        void addCallback(const RtCallback &cb);

        void stopWorker();

        /** Re-init the worker DB connection and spawn a new worker thread. */
        void restartWorker();

        /** Signal the worker (SQLite) to wake and drain the change log now. */
        void notify();

    private:
        void run();

        void runSQlite();

#if MB_HAS_POSTGRESQL
        void runPostgreSQL();
#endif

        bool initSQLite();

#if MB_HAS_POSTGRESQL
        bool initPSQL();
#endif

        void pruneChangeLog(int up_to_id); // Delete consumed rows from mb_change_log (SQLite)
        void sampleChangeLogRows(); // COUNT(*) on the read-only connection, once per wake
        [[nodiscard]] bool hasEntitySubscribers(const std::string &entity, const std::string &row_id) const;
        [[nodiscard]] json loadPublicRow(const std::string &entity, const std::string &row_id) const;
        void hydrateSqliteChange(json &event) const;

        const MantisBase &mApp; // Owning application (injected)
        int last_id = -1; // Last db ID to be queried, only query newer than this
        int m_lastPrunedId = 0; // Highest mb_change_log id already pruned
        std::string last_ts = getCurrentTimestampUTC(); // When last is not set, use timestamp value in UTC

        std::string m_db_type;
        RtCallback m_callback;
        std::atomic<bool> m_running;
        bool m_notified = false; // set by notify(); guarded by mtx
        std::thread th;
        std::mutex mtx;
        std::condition_variable cv;
        std::unique_ptr<soci::session> sql_ro;

#if MB_HAS_POSTGRESQL
        std::unique_ptr<PGconn, decltype(&PQfinish)> psql{nullptr, &PQfinish};
#endif
    };
}

#endif //MANTISBASE_REALTIME_H
