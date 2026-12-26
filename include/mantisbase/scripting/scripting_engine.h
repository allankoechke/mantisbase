/**
 * @file scripting_engine.h
 * @brief Duktape VM lifecycle, recursive-mutex execution, and deadman switch.
 */

#ifndef MB_SCRIPTING_ENGINE_H
#define MB_SCRIPTING_ENGINE_H

#ifdef MB_SCRIPTING_ENABLED

#include <dukglue/dukglue.h>
#include <memory>
#include <mutex>
#include <string>
#include <mantisbase/core/types.h>

struct duk_hthread;
typedef struct duk_hthread duk_context;

namespace mb {
    class MantisBase;
    class MbHttp;
    class MbRequest;
    class MbResponse;
    class MbScriptWorkers;

    /**
     * @brief Owns the Duktape heap and serializes all JS execution.
     *
     * One instance per @ref MantisBase. Handlers and middleware run under
     * @ref withLock because Drogon serves requests on worker threads. The mutex
     * is recursive so a JS CRUD call can fire record hooks on the same thread.
     */
    class MANTISBASE_API MbScriptingEngine {
    public:
        explicit MbScriptingEngine(MantisBase &app);
        ~MbScriptingEngine();

        MbScriptingEngine(const MbScriptingEngine &) = delete;
        MbScriptingEngine &operator=(const MbScriptingEngine &) = delete;

        /** Create heap, register bindings. No-op when disabled at runtime. */
        void init();

        /** Load scriptsDir/main.mb.js (fallback index.mantis.js). */
        void loadStartScript();

        /** Load a script relative to scriptsDir. */
        void loadScript(const std::string &relativePath);

        void fireOnServerStart();
        void fireOnServerShutdown();
        void fireOnRecordCreated(const std::string &entity, const std::string &recordId);
        void fireOnRecordUpdated(const std::string &entity, const std::string &recordId);

        [[nodiscard]] duk_context *ctx() const;
        [[nodiscard]] bool isActive() const { return m_ctx != nullptr; }

        /** Active engine for bindings (set for lifetime of init..destroy). */
        [[nodiscard]] static MbScriptingEngine *active();

        /** Bind this thread to a worker heap. Pass nullptr to restore the main heap. */
        void setThreadContext(duk_context *ctx);

        /** Ask every script worker to stop and join its thread. */
        void stopWorkers();

        /** Run @p fn while holding the script mutex. */
        template<typename Fn>
        auto withLock(Fn &&fn) -> decltype(fn()) {
            std::lock_guard lock(m_mutex);
            return fn();
        }

        bool pcallBool(const DukValue &fn, MbRequest &req, MbResponse &res);
        void pcallVoid(const DukValue &fn, MbRequest &req, MbResponse &res);

        /** Evaluate a migration file; throws if the script fails or does not call migrate(). */
        void evalMigrationFile(const std::string &filePath);
        void setMigrationUp(DukValue up);
        void setMigrationDown(DukValue down);
        void clearMigrationDown();
        void clearMigrationHandlers();
        [[nodiscard]] bool hasMigrationUp() const;
        [[nodiscard]] bool hasMigrationDown() const;
        void callMigrationUp(MantisBase *app);
        void callMigrationDown(MantisBase *app);

    private:
        void registerBindings() const;
        void evalFile(const std::string &filePath);
        void evalString(const std::string &content, const std::string &label);
        [[nodiscard]] bool isRuntimeDisabled() const;

        MantisBase &m_app;
        duk_context *m_ctx = nullptr;
        std::unique_ptr<MbHttp> m_http;
        std::unique_ptr<MbScriptWorkers> m_workers;
        mutable std::recursive_mutex m_mutex;
        static MbScriptingEngine *s_active;
        DukValue m_migrationUp;
        DukValue m_migrationDown;
        bool m_hasMigrationUp = false;
        bool m_hasMigrationDown = false;
    };
}

#endif // MB_SCRIPTING_ENABLED
#endif // MB_SCRIPTING_ENGINE_H
