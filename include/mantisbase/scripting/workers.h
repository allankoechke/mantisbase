/**
 * @file workers.h
 * @brief Background script workers with their own Duktape heaps.
 */

#ifndef MANTISBASE_SCRIPTING_WORKERS_H
#define MANTISBASE_SCRIPTING_WORKERS_H

#ifdef MB_SCRIPTING_ENABLED

#include <duktape.h>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../export.h"

namespace mb {
    class MantisBase;
    class MbScriptingEngine;

    /** One script running on its own thread and heap. */
    class MANTISBASE_API MbScriptWorker {
    public:
        [[nodiscard]] bool running() const;
        [[nodiscard]] std::string error() const;
        [[nodiscard]] std::string path() const;
        void stop();
        duk_ret_t join(duk_context *ctx);

    private:
        friend class MbScriptWorkers;
        struct State;
        explicit MbScriptWorker(std::shared_ptr<State> state);
        std::shared_ptr<State> state_;
        static thread_local State *t_current;
    };

    /**
     * Starts script workers and joins every worker thread before shutdown.
     * A worker heap does not share objects with the main script.
     */
    class MANTISBASE_API MbScriptWorkers {
    public:
        MbScriptWorkers(MantisBase &app, MbScriptingEngine &engine);
        ~MbScriptWorkers();

        MbScriptWorkers(const MbScriptWorkers &) = delete;
        MbScriptWorkers &operator=(const MbScriptWorkers &) = delete;

        duk_ret_t run(duk_context *ctx);
        [[nodiscard]] bool stopping() const;

        /** Ask every worker to stop, then join its thread. */
        void stopAll();

    private:
        MantisBase &app_;
        MbScriptingEngine &engine_;
        std::mutex mutex_;
        std::vector<std::shared_ptr<MbScriptWorker::State>> workers_;
        bool closed_ = false;
    };
}

#endif // MB_SCRIPTING_ENABLED
#endif // MANTISBASE_SCRIPTING_WORKERS_H
