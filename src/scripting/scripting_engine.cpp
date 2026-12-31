#include "../../include/mantisbase/scripting/scripting_engine.h"

#ifdef MB_SCRIPTING_ENABLED

#include <duktape.h>
#include <dukglue/dukglue.h>

#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/scripting/bindings.h"
#include "../../include/mantisbase/scripting/http_client.h"
#include "../../include/mantisbase/scripting/migration_schemas.h"
#include "../../include/mantisbase/scripting/script_lock.h"
#include "../../include/mantisbase/scripting/workers.h"
#include "../../include/mantisbase/core/database.h"
#include "../../include/mantisbase/core/exceptions.h"
#include "../../include/mantisbase/core/files.h"
#include "../../include/mantisbase/core/http.h"
#include "../../include/mantisbase/core/realtime_hub.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace mb {
    namespace {
        thread_local duk_context *t_thread_ctx = nullptr;

        constexpr const char *kCallsKey = "mb_script_calls";
        constexpr std::size_t kMaxQueuedHooks = 10000;

        // The call this OS thread is running on the main heap.
        struct ActiveCall {
            MbScriptingEngine *engine = nullptr;
            duk_context *ctx = nullptr;
            int pins = 0;
            bool released = false;
        };
        thread_local ActiveCall t_call;

        struct HandlerCall {
            MbRequest *req;
            MbResponse *res;
            bool *result;
        };

        // DukValue only pushes onto the context it was created on.
        void callHandler(duk_context *ctx, const DukValue &fn, MbRequest *req, MbResponse *res, bool *result) {
            if (fn.context() == nullptr) {
                duk_push_undefined(ctx);
            } else {
                fn.push();
                if (fn.context() != ctx)
                    duk_xmove_top(ctx, fn.context(), 1);
            }
            HandlerCall call{req, res, result};
            const auto rc = duk_safe_call(ctx, [](duk_context *ctx, void *data) -> duk_ret_t {
                const auto *call = static_cast<HandlerCall *>(data);
                if (!duk_is_callable(ctx, 0))
                    return duk_error(ctx, DUK_ERR_TYPE_ERROR, "Object is not callable");
                dukglue_push(ctx, call->req);
                dukglue_push(ctx, call->res);
                duk_call(ctx, 2);
                if (call->result)
                    dukglue_read(ctx, -1, call->result);
                return 1;
            }, &call, 1, 1);
            if (rc != 0)
                throw DukErrorException(ctx, rc);
            duk_pop(ctx);
        }
    }

    MbScriptUnlock::MbScriptUnlock() {
        if (t_call.engine == nullptr || t_call.pins > 0 || t_call.released)
            return;
        // During a migration every caller shares one transaction.
        const auto *db = t_call.engine->m_app.duk_db();
        if (db == nullptr || db->hasMigrationSession())
            return;
        // A hook defined earlier in this call must see writes made meanwhile.
        t_call.engine->refreshRecordHooks();
        duk_require_stack(t_call.ctx, 2);
        duk_suspend(t_call.ctx, &m_state);
        t_call.engine->m_mutex.unlock();
        t_call.released = true;
        m_released = true;
    }

    MbScriptUnlock::~MbScriptUnlock() {
        if (!m_released)
            return;
        t_call.engine->m_mutex.lock();
        t_call.released = false;
        duk_resume(t_call.ctx, &m_state);
    }

    MbScriptPin::MbScriptPin() { ++t_call.pins; }
    MbScriptPin::~MbScriptPin() { --t_call.pins; }

    void pinScriptCall() {
        if (t_call.engine != nullptr)
            ++t_call.pins;
    }

    MbScriptingEngine *MbScriptingEngine::s_active = nullptr;

    MbScriptingEngine::MbScriptingEngine(MantisBase &app) : m_app(app) {}

    MbScriptingEngine::~MbScriptingEngine() {
        stopWorkers();
        stopRecordHooks();
        m_workers.reset();
        if (s_active == this) {
            s_active = nullptr;
        }
        if (m_ctx) {
            clearMigrationHandlers();
            duk_destroy_heap(m_ctx);
            m_ctx = nullptr;
        }
        m_http.reset();
    }

    MbScriptingEngine *MbScriptingEngine::active() {
        return s_active;
    }

    duk_context *MbScriptingEngine::ctx() const {
        return t_thread_ctx ? t_thread_ctx : m_ctx;
    }

    void MbScriptingEngine::setThreadContext(duk_context *ctx) {
        t_thread_ctx = ctx;
    }

    void MbScriptingEngine::stopWorkers() {
        if (m_workers)
            m_workers->stopAll();
    }

    bool MbScriptingEngine::isRuntimeDisabled() const {
        if (m_app.isScriptingDisabled()) {
            return true;
        }
        if (getEnvOrDefault("MB_SCRIPTING_DISABLED", "0") == "1") {
            return true;
        }
        return false;
    }

    void MbScriptingEngine::init() {
        if (isRuntimeDisabled()) {
            m_app.logger().warn(
                "Scripting",
                "JavaScript scripting disabled (MB_SCRIPTING_DISABLED or --disable-scripting).");
            return;
        }

        m_ctx = duk_create_heap_default();
        if (!m_ctx) {
            m_app.logger().critical("Scripting", "Failed to create Duktape heap");
            return;
        }

        s_active = this;
        m_http = std::make_unique<MbHttp>();
        m_workers = std::make_unique<MbScriptWorkers>(m_app, *this);
        registerBindings();
    }

    void MbScriptingEngine::registerBindings() const {
        registerHttpBindings(m_ctx, m_http.get());
        registerAppBindings(m_ctx, &m_app);
        registerEntityBindings(m_ctx);
        registerRequestBindings(m_ctx);
        registerResponseBindings(m_ctx);
        registerConsoleBindings(m_ctx);
        registerUtilsBindings(m_ctx);
        registerDatabaseBindings(m_ctx);
        registerRouterBindings(m_ctx);
        registerSettingsBindings(m_ctx);
        registerAuthBindings(m_ctx);
        registerMailerBindings(m_ctx);
        registerMiddlewareBindings(m_ctx);
        registerFilesBindings(m_ctx);
        registerLogsBindings(m_ctx);
        registerRealtimeBindings(m_ctx);
        registerRequireBindings(m_ctx, m_app.scriptsDir());
        registerWorkerBindings(m_ctx, m_workers.get());
        registerMigrationBindings(m_ctx, m_app.duk_schemas());
    }

    void MbScriptingEngine::loadStartScript() {
        if (!m_ctx) {
            return;
        }

        const auto scripts_dir = fs::path(m_app.scriptsDir());
        const auto main_script = scripts_dir / "main.mb.js";

        if (fs::exists(main_script)) {
            evalFile(main_script.string());
            return;
        }

        m_app.logger().trace(
            "Scripting",
            fmt::format("No entry script found in scripts dir (expected main.mb.js)"));
    }

    void MbScriptingEngine::loadScript(const std::string &relativePath) {
        if (!m_ctx) {
            return;
        }
        const fs::path script_path(relativePath);
        const auto full_path = script_path.is_absolute()
                                   ? script_path
                                   : fs::path(m_app.scriptsDir()) / relativePath;
        evalFile(full_path.string());
    }

    void MbScriptingEngine::evalFile(const std::string &filePath) {
        if (!fs::exists(fs::path(filePath))) {
            m_app.logger().trace(
                "Scripting",
                fmt::format("Script file does not exist: `{}`", filePath));
            return;
        }

        std::ifstream file(filePath);
        std::stringstream buffer;
        buffer << file.rdbuf();
        evalString(buffer.str(), filePath);
    }

    void MbScriptingEngine::evalString(const std::string &content, const std::string &label) {
        if (!m_ctx) {
            return;
        }

        try {
            withLock([&]() {
                const MbScriptPin pin;
                try {
                    dukglue_peval<void>(ctx(), content.c_str());
                } catch (...) {
                    refreshRecordHooks();
                    throw;
                }
                refreshRecordHooks();
            });
        } catch (const DukErrorException &e) {
            m_app.logger().critical(
                "Scripting",
                fmt::format("Error executing `{}`: {}", label, e.what()));
        }
    }

    void MbScriptingEngine::fireOnServerStart() {
        if (!m_ctx) {
            return;
        }
        withLock([&]() {
            MbScriptingHooks::fireOnServerStart(m_ctx);
            refreshRecordHooks();
        });
    }

    void MbScriptingEngine::fireOnServerShutdown() {
        stopWorkers();
        stopRecordHooks();
        if (!m_ctx) {
            return;
        }
        withLock([&]() {
            MbScriptingHooks::fireOnServerShutdown(m_ctx);
        });
        stopWorkers();
    }

    duk_context *MbScriptingEngine::acquireCallContext() {
        if (!m_idleCalls.empty()) {
            auto *ctx = m_idleCalls.back();
            m_idleCalls.pop_back();
            return ctx;
        }
        // Rooted in the heap stash, keyed by address.
        duk_push_heap_stash(m_ctx);
        if (!duk_get_prop_string(m_ctx, -1, kCallsKey)) {
            duk_pop(m_ctx);
            duk_push_object(m_ctx);
            duk_dup_top(m_ctx);
            duk_put_prop_string(m_ctx, -3, kCallsKey);
        }
        duk_push_thread(m_ctx);
        auto *ctx = duk_get_context(m_ctx, -1);
        duk_put_prop_string(m_ctx, -2, fmt::format("{}", fmt::ptr(ctx)).c_str());
        duk_pop_2(m_ctx);
        return ctx;
    }

    void MbScriptingEngine::releaseCallContext(duk_context *ctx, const bool reusable) {
        if (reusable) {
            duk_set_top(ctx, 0);
            m_idleCalls.push_back(ctx);
            return;
        }
        // A C++ exception unwound through Duktape and left frames on this thread.
        duk_push_heap_stash(m_ctx);
        duk_get_prop_string(m_ctx, -1, kCallsKey);
        duk_del_prop_string(m_ctx, -1, fmt::format("{}", fmt::ptr(ctx)).c_str());
        duk_pop_2(m_ctx);
    }

    template<typename Fn>
    auto MbScriptingEngine::runCall(Fn &&fn) -> decltype(fn(static_cast<duk_context *>(nullptr))) {
        std::lock_guard lock(m_mutex);
        if (t_call.engine != nullptr) {
            // Nested on the same OS thread: stay on the stack already in use.
            const MbScriptPin pin;
            return fn(t_call.ctx);
        }

        struct Scope {
            MbScriptingEngine *engine;
            duk_context *ctx;
            duk_context *previous;
            int exceptions = std::uncaught_exceptions();

            explicit Scope(MbScriptingEngine *owner)
                : engine(owner), ctx(owner->acquireCallContext()), previous(t_thread_ctx) {
                t_call = {engine, ctx, 0};
                t_thread_ctx = ctx;
            }

            ~Scope() {
                t_call = {};
                t_thread_ctx = previous;
                engine->refreshRecordHooks();
                engine->releaseCallContext(ctx, std::uncaught_exceptions() <= exceptions);
            }
        } scope(this);
        return fn(scope.ctx);
    }

    void MbScriptingEngine::refreshRecordHooks() {
        // Protected, because a script may define these globals as throwing getters.
        int found = 0;
        duk_safe_call(m_ctx, [](duk_context *ctx, void *out) -> duk_ret_t {
            auto *flags = static_cast<int *>(out);
            duk_get_global_string(ctx, "onRecordCreated");
            if (duk_is_function(ctx, -1)) *flags |= 1;
            duk_get_global_string(ctx, "onRecordUpdated");
            if (duk_is_function(ctx, -1)) *flags |= 2;
            return 0;
        }, &found, 0, 1);
        duk_pop(m_ctx);
        m_hasCreatedHook.store((found & 1) != 0);
        m_hasUpdatedHook.store((found & 2) != 0);
    }

    void MbScriptingEngine::fireOnRecordCreated(const std::string &entity, const std::string &recordId) {
        if (t_call.engine == this && !t_call.released && !m_hasCreatedHook.load())
            refreshRecordHooks();
        if (m_hasCreatedHook.load())
            queueRecordHook(true, entity, recordId);
    }

    void MbScriptingEngine::fireOnRecordUpdated(const std::string &entity, const std::string &recordId) {
        if (t_call.engine == this && !t_call.released && !m_hasUpdatedHook.load())
            refreshRecordHooks();
        if (m_hasUpdatedHook.load())
            queueRecordHook(false, entity, recordId);
    }

    void MbScriptingEngine::queueRecordHook(const bool created, const std::string &entity,
                                            const std::string &recordId) {
        // The write is already committed, so nothing here may fail the caller.
        try {
            std::lock_guard lock(m_hookMutex);
            if (m_hooksStopped)
                return;
            if (m_hookQueue.size() >= kMaxQueuedHooks) {
                m_app.logger().warn("Scripting", fmt::format(
                    "Record hook queue is full; dropped the hook for `{}` record `{}`", entity, recordId));
                return;
            }
            if (!m_hookThread.joinable())
                m_hookThread = std::thread([this] { runRecordHooks(); });
            m_hookQueue.push_back({created, entity, recordId});
            m_hookReady.notify_one();
        } catch (const std::exception &e) {
            m_app.logger().critical("Scripting", fmt::format("Could not queue record hook: {}", e.what()));
        }
    }

    void MbScriptingEngine::runRecordHooks() {
        std::unique_lock lock(m_hookMutex);
        while (true) {
            m_hookReady.wait(lock, [this] { return m_hooksStopped || !m_hookQueue.empty(); });
            if (m_hookQueue.empty())
                return;
            const auto event = std::move(m_hookQueue.front());
            m_hookQueue.pop_front();
            m_hookRunning = true;
            lock.unlock();
            try {
                runCall([&](duk_context *ctx) {
                    if (event.created)
                        MbScriptingHooks::fireOnRecordCreated(ctx, event.entity, event.recordId);
                    else
                        MbScriptingHooks::fireOnRecordUpdated(ctx, event.entity, event.recordId);
                    duk_gc(ctx, 0); // Return database sessions the hook leased.
                });
            } catch (const std::exception &e) {
                m_app.logger().critical("Scripting", fmt::format("Record hook error: {}", e.what()));
            } catch (...) {
                m_app.logger().critical("Scripting", "Record hook error");
            }
            lock.lock();
            m_hookRunning = false;
            if (m_hookQueue.empty())
                m_hookIdle.notify_all();
        }
    }

    bool MbScriptingEngine::flushRecordHooks(const std::chrono::milliseconds timeout) {
        std::unique_lock lock(m_hookMutex);
        return m_hookIdle.wait_for(lock, timeout, [this] { return m_hookQueue.empty() && !m_hookRunning; });
    }

    void MbScriptingEngine::stopRecordHooks() {
        std::thread worker;
        {
            std::lock_guard lock(m_hookMutex);
            m_hooksStopped = true;
            m_hookReady.notify_all();
            if (!m_hookThread.joinable())
                return;
            if (m_hookThread.get_id() == std::this_thread::get_id()) {
                // A hook called app.close().
                m_hookQueue.clear();
                m_hookThread.detach();
                return;
            }
            worker = std::move(m_hookThread);
        }
        // The hook thread may need the script lock to finish.
        const MbScriptUnlock unlock;
        worker.join();
    }

    bool MbScriptingEngine::pcallBool(const DukValue &fn, MbRequest &req, MbResponse &res) {
        return runCall([&](duk_context *ctx) -> bool {
            MbFilesMgr::bindScriptRequest(&req);
            RealtimeHub::bindScriptRequest(&req);
            // dukglue keys native wrappers by C++ pointer. Request objects live on
            // the worker-thread stack, and Windows reuse of those stacks otherwise
            // hands the next call a wrapper whose type_info belongs to a previous
            // MbRequest/MbResponse (or a dangling pointer into a freed stack).
            const auto release = [&]() {
                dukglue_invalidate_object(ctx, &req);
                dukglue_invalidate_object(ctx, &res);
                MbFilesMgr::bindScriptRequest(nullptr);
                RealtimeHub::bindScriptRequest(nullptr);
                duk_gc(ctx, 0);
            };
            try {
                bool ok = false;
                callHandler(ctx, fn, &req, &res, &ok);
                release();
                return ok;
            } catch (const DukErrorException &e) {
                release();
                m_app.logger().critical("Scripting", fmt::format("JS middleware error: {}", e.what()));
                return false;
            }
        });
    }

    void MbScriptingEngine::pcallVoid(const DukValue &fn, MbRequest &req, MbResponse &res) {
        runCall([&](duk_context *ctx) {
            MbFilesMgr::bindScriptRequest(&req);
            RealtimeHub::bindScriptRequest(&req);
            const auto release = [&]() {
                dukglue_invalidate_object(ctx, &req);
                dukglue_invalidate_object(ctx, &res);
                MbFilesMgr::bindScriptRequest(nullptr);
                RealtimeHub::bindScriptRequest(nullptr);
                duk_gc(ctx, 0);
            };
            try {
                callHandler(ctx, fn, &req, &res, nullptr);
                release();
            } catch (const DukErrorException &e) {
                release();
                m_app.logger().critical("Scripting", fmt::format("JS handler error: {}", e.what()));
            }
        });
    }

    void MbScriptingEngine::evalMigrationFile(const std::string &filePath) {
        if (!m_ctx)
            throw MbException(500, "JavaScript scripting is required to run migrations.");

        std::ifstream file(filePath);
        if (!file.is_open())
            throw MbException(400, fmt::format("Could not open migration file `{}`",
                                              fs::path(filePath).filename().string()));

        std::stringstream buffer;
        buffer << file.rdbuf();

        withLock([&]() {
            const MbScriptPin pin;
            clearMigrationHandlers();
            try {
                dukglue_peval<void>(m_ctx, buffer.str().c_str());
            } catch (const DukErrorException &e) {
                throw MbException(400, fmt::format("Error executing migration `{}`: {}",
                                                  fs::path(filePath).filename().string(), e.what()));
            }
        });

        if (!m_hasMigrationUp)
            throw MbException(400, fmt::format("Migration `{}` must call migrate(up, down?).",
                                              fs::path(filePath).filename().string()));
    }

    void MbScriptingEngine::setMigrationUp(DukValue up) {
        m_migrationUp = std::move(up);
        m_hasMigrationUp = true;
    }

    void MbScriptingEngine::setMigrationDown(DukValue down) {
        m_migrationDown = std::move(down);
        m_hasMigrationDown = true;
    }

    void MbScriptingEngine::clearMigrationDown() {
        m_migrationDown = DukValue();
        m_hasMigrationDown = false;
    }

    void MbScriptingEngine::clearMigrationHandlers() {
        m_migrationUp = DukValue();
        m_migrationDown = DukValue();
        m_hasMigrationUp = false;
        m_hasMigrationDown = false;
    }

    bool MbScriptingEngine::hasMigrationUp() const { return m_hasMigrationUp; }
    bool MbScriptingEngine::hasMigrationDown() const { return m_hasMigrationDown; }

    void MbScriptingEngine::callMigrationUp(MantisBase *app) {
        withLock([&]() {
            try {
                const MbScriptPin pin;
                dukglue_pcall<void>(m_ctx, m_migrationUp, app);
                duk_gc(m_ctx, 0);
            } catch (const DukErrorException &e) {
                duk_gc(m_ctx, 0);
                throw MbException(400, fmt::format("Migration up failed: {}", e.what()));
            }
        });
    }

    void MbScriptingEngine::callMigrationDown(MantisBase *app) {
        if (!m_hasMigrationDown)
            throw MbException(400, "Migration has no down function.");
        withLock([&]() {
            try {
                const MbScriptPin pin;
                dukglue_pcall<void>(m_ctx, m_migrationDown, app);
                duk_gc(m_ctx, 0);
            } catch (const DukErrorException &e) {
                duk_gc(m_ctx, 0);
                throw MbException(400, fmt::format("Migration down failed: {}", e.what()));
            }
        });
    }
}

#endif // MB_SCRIPTING_ENABLED
