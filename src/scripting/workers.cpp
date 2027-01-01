#include "../../include/mantisbase/scripting/workers.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/scripting/bindings.h"
#include "../../include/mantisbase/scripting/http_client.h"
#include "../../include/mantisbase/scripting/script_lock.h"
#include "../../include/mantisbase/scripting/scripting_engine.h"

#include <dukglue/dukglue.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace mb {
    namespace {
        constexpr std::size_t kMaxWorkers = 32;

        bool isInside(const fs::path &root, const fs::path &path) {
            std::error_code ec;
            const auto canon_root = fs::weakly_canonical(root, ec);
            if (ec)
                return false;
            const auto canon = fs::weakly_canonical(path, ec);
            if (ec)
                return false;
            const auto rel = canon.lexically_relative(canon_root);
            if (rel.empty())
                return false;
            const auto text = rel.generic_string();
            return text == "." || (text.rfind("..", 0) != 0 && text.find("../") == std::string::npos);
        }

        std::string readFile(const fs::path &path) {
            std::ifstream input(path, std::ios::binary);
            if (!input)
                return {};
            std::ostringstream buffer;
            buffer << input.rdbuf();
            return buffer.str();
        }

        void registerWorkerHeap(duk_context *ctx, MantisBase &app, MbHttp *http, MbScriptWorkers *workers) {
            registerHttpBindings(ctx, http);
            registerAppBindings(ctx, &app);
            registerEntityBindings(ctx);
            registerConsoleBindings(ctx);
            registerUtilsBindings(ctx);
            registerDatabaseBindings(ctx);
            registerSettingsBindings(ctx);
            registerAuthBindings(ctx);
            registerMailerBindings(ctx);
            registerFilesBindings(ctx);
            registerLogsBindings(ctx);
            registerRealtimeBindings(ctx);
            registerRequireBindings(ctx, app.scriptsDir());
            registerWorkerBindings(ctx, workers);
        }
    }

    struct MbScriptWorker::State {
        std::string path;
        std::string source;
        std::thread thread;
        std::atomic<bool> stop{false};
        std::atomic<bool> running{false};
        std::mutex mutex;
        std::condition_variable cv;
        std::string error;
        bool joined = false;
    };

    thread_local MbScriptWorker::State *MbScriptWorker::t_current = nullptr;

    MbScriptWorker::MbScriptWorker(std::shared_ptr<State> state) : state_(std::move(state)) {}

    bool MbScriptWorker::running() const {
        return state_->running.load();
    }

    std::string MbScriptWorker::error() const {
        std::lock_guard lock(state_->mutex);
        return state_->error;
    }

    std::string MbScriptWorker::path() const {
        return state_->path;
    }

    void MbScriptWorker::stop() {
        state_->stop.store(true);
    }

    duk_ret_t MbScriptWorker::join(duk_context *ctx) {
        if (t_current == state_.get())
            return duk_error(ctx, DUK_ERR_ERROR, "A worker cannot join itself");

        int timeout_ms = -1;
        if (duk_get_top(ctx) >= 1 && !duk_is_null_or_undefined(ctx, 0)) {
            if (!duk_is_number(ctx, 0))
                return duk_error(ctx, DUK_ERR_TYPE_ERROR, "join timeout must be a number of milliseconds");
            timeout_ms = static_cast<int>(duk_get_number(ctx, 0));
        }

        const auto state = state_;
        const bool joined = withoutScriptLock([&] {
            std::unique_lock lock(state->mutex);
            const auto done = [&] { return !state->running.load(); };
            if (timeout_ms < 0)
                state->cv.wait(lock, done);
            else if (!state->cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), done))
                return false;

            if (!state->joined && state->thread.joinable()) {
                state->thread.join();
                state->joined = true;
            }
            return true;
        });
        duk_push_boolean(ctx, joined);
        return 1;
    }

    MbScriptWorkers::MbScriptWorkers(MantisBase &app, MbScriptingEngine &engine)
        : app_(app), engine_(engine) {}

    MbScriptWorkers::~MbScriptWorkers() {
        {
            std::lock_guard lock(mutex_);
            closed_ = true;
        }
        stopAll();
    }

    bool MbScriptWorkers::stopping() const {
        return MbScriptWorker::t_current != nullptr && MbScriptWorker::t_current->stop.load();
    }

    void MbScriptWorkers::stopAll() {
        std::vector<std::shared_ptr<MbScriptWorker::State>> workers;
        {
            std::lock_guard lock(mutex_);
            workers = workers_;
        }
        for (const auto &worker : workers)
            worker->stop.store(true);
        for (const auto &worker : workers) {
            {
                std::unique_lock lock(worker->mutex);
                worker->cv.wait(lock, [&] { return !worker->running.load(); });
            }
            std::lock_guard lock(worker->mutex);
            if (!worker->joined && worker->thread.joinable()) {
                worker->thread.join();
                worker->joined = true;
            }
        }
    }

    duk_ret_t MbScriptWorkers::run(duk_context *ctx) {
        if (!duk_is_string(ctx, 0))
            return duk_error(ctx, DUK_ERR_TYPE_ERROR, "workers.run() expects a script path");

        duk_errcode_t err_code = 0;
        {
            const std::string id = duk_get_string(ctx, 0);
            auto fail = [&](duk_errcode_t code, const std::string &message) {
                duk_push_lstring(ctx, message.data(), static_cast<duk_size_t>(message.size()));
                err_code = code;
            };

            if (id.empty()) {
                fail(DUK_ERR_ERROR, std::format("Cannot find script '{}'", id));
            } else {
                std::error_code ec;
                const auto root = fs::weakly_canonical(fs::absolute(app_.scriptsDir(), ec), ec);
                const fs::path requested(id);
                const auto candidate = requested.is_absolute() ? requested : root / requested;
                if (!isInside(root, candidate) || !fs::is_regular_file(candidate, ec)) {
                    fail(DUK_ERR_ERROR, std::format("Cannot find script '{}'", id));
                } else {
                    const auto resolved = fs::weakly_canonical(candidate, ec);
                    const auto source = readFile(resolved);
                    std::ifstream probe(resolved, std::ios::binary);
                    if (!probe) {
                        fail(DUK_ERR_ERROR, std::format("Cannot read script '{}'", id));
                    } else {
                        auto state = std::make_shared<MbScriptWorker::State>();
                        state->path = resolved.string();
                        state->source = source;

                        {
                            std::lock_guard lock(mutex_);
                            if (closed_) {
                                fail(DUK_ERR_ERROR, "Script workers are stopped");
                            } else {
                                std::size_t running = 0;
                                for (const auto &worker : workers_) {
                                    if (worker->running.load())
                                        ++running;
                                }
                                if (running >= kMaxWorkers)
                                    fail(DUK_ERR_ERROR, "Too many script workers");
                                else
                                    workers_.push_back(state);
                            }
                        }

                        if (err_code == 0) {
                            state->running.store(true);
                            try {
                                state->thread = std::thread([this, state] {
                                MbScriptWorker::t_current = state.get();
                                duk_context *heap = duk_create_heap_default();
                                std::unique_ptr<MbHttp> http;
                                if (heap == nullptr) {
                                    std::lock_guard lock(state->mutex);
                                    state->error = "Failed to create worker heap";
                                } else {
                                    engine_.setThreadContext(heap);
                                    try {
                                        http = std::make_unique<MbHttp>();
                                        registerWorkerHeap(heap, app_, http.get(), this);
                                        if (duk_peval_string(heap, state->source.c_str()) != 0) {
                                            std::lock_guard lock(state->mutex);
                                            state->error = duk_safe_to_string(heap, -1);
                                        }
                                    } catch (const std::exception &ex) {
                                        std::lock_guard lock(state->mutex);
                                        state->error = ex.what();
                                    }
                                    duk_destroy_heap(heap);
                                    http.reset();
                                    engine_.setThreadContext(nullptr);
                                }
                                MbScriptWorker::t_current = nullptr;
                                {
                                    std::lock_guard lock(state->mutex);
                                    state->running.store(false);
                                }
                                state->cv.notify_all();
                                });
                            } catch (const std::exception &) {
                                {
                                    std::lock_guard lock(state->mutex);
                                    state->running.store(false);
                                }
                                state->cv.notify_all();
                                fail(DUK_ERR_ERROR, "Failed to start script worker");
                            }

                            if (err_code == 0) {
                                auto worker = std::shared_ptr<MbScriptWorker>(new MbScriptWorker(state));
                                dukglue::types::DukType<std::shared_ptr<MbScriptWorker>>::push<std::shared_ptr<MbScriptWorker>>(ctx, worker);
                                return 1;
                            }
                        }
                    }
                }
            }
        }
        return duk_error(ctx, err_code, "%s", duk_get_string(ctx, -1));
    }

    void registerWorkerBindings(duk_context *ctx, MbScriptWorkers *workers) {
        dukglue_register_method(ctx, &MbScriptWorker::running, "running");
        dukglue_register_method(ctx, &MbScriptWorker::error, "error");
        dukglue_register_method(ctx, &MbScriptWorker::path, "path");
        dukglue_register_method(ctx, &MbScriptWorker::stop, "stop");
        dukglue_register_method_varargs(ctx, &MbScriptWorker::join, "join");

        dukglue_register_method_varargs(ctx, &MbScriptWorkers::run, "run");
        dukglue_register_method(ctx, &MbScriptWorkers::stopping, "stopping");
        dukglue_register_global(ctx, workers, "workers");
    }
}

#endif // MB_SCRIPTING_ENABLED
