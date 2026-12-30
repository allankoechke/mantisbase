/**
 * @file script_lock.h
 * @brief Let other scripts run while a native binding waits on I/O.
 */

#ifndef MANTISBASE_SCRIPTING_SCRIPT_LOCK_H
#define MANTISBASE_SCRIPTING_SCRIPT_LOCK_H

#ifdef MB_SCRIPTING_ENABLED

#include <duktape.h>

#include <utility>

#include "../export.h"

namespace mb {
    /**
     * Releases the script lock for the lifetime of this object, so other routes
     * and hooks can run JavaScript meanwhile.
     *
     * Does nothing outside a route handler, middleware or record hook (startup
     * scripts, migrations, workers), inside an @ref MbScriptPin, or once the
     * current call has leased a database session.
     *
     * Do not touch the Duktape heap while this object is alive, and do not raise
     * a Duktape error: `duk_error` skips destructors.
     */
    class MANTISBASE_API MbScriptUnlock {
    public:
        MbScriptUnlock();
        ~MbScriptUnlock();

        MbScriptUnlock(const MbScriptUnlock &) = delete;
        MbScriptUnlock &operator=(const MbScriptUnlock &) = delete;

    private:
        alignas(void *) duk_thread_state m_state{};
        bool m_released = false;
    };

    /** Keeps the script lock held through blocking calls in this scope. */
    class MANTISBASE_API MbScriptPin {
    public:
        MbScriptPin();
        ~MbScriptPin();

        MbScriptPin(const MbScriptPin &) = delete;
        MbScriptPin &operator=(const MbScriptPin &) = delete;
    };

    /**
     * Keep the script lock until the current call returns. Used when a script
     * leases a database session: it may hold a transaction or most of the pool.
     */
    MANTISBASE_API void pinScriptCall();

    /** Run @p fn, which must not use the Duktape heap, without the script lock. */
    template<typename Fn>
    decltype(auto) withoutScriptLock(Fn &&fn) {
        const MbScriptUnlock unlock;
        return std::forward<Fn>(fn)();
    }
} // namespace mb

#endif // MB_SCRIPTING_ENABLED
#endif // MANTISBASE_SCRIPTING_SCRIPT_LOCK_H
