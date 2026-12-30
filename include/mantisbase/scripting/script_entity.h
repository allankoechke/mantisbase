/**
 * @file script_entity.h
 * @brief JavaScript-facing wrapper around MbEntity CRUD.
 */

#ifndef MANTISBASE_SCRIPTING_SCRIPT_ENTITY_H
#define MANTISBASE_SCRIPTING_SCRIPT_ENTITY_H

#include <string>

#include "../core/models/entity.h"
#include "script_json.h"

struct duk_hthread;
typedef struct duk_hthread duk_context;

namespace mb {
    /**
     * Copyable entity handle for Duktape. Methods accept and return
     * MbScriptJson so objects round-trip without dukglue tuple wrapping.
     *
     * In-process calls skip HTTP access rules, matching Python Entity.
     */
    class MbScriptEntity {
    public:
        MbScriptEntity(const MantisBase &app, std::string name);

        [[nodiscard]] std::string id() const;
        [[nodiscard]] std::string name() const;
        [[nodiscard]] std::string type() const;
        [[nodiscard]] MbScriptJson schema() const;
        [[nodiscard]] MbScriptJson fields() const;

        duk_ret_t createJs(duk_context *ctx) const;
        duk_ret_t listJs(duk_context *ctx) const;
        duk_ret_t listPageJs(duk_context *ctx) const;
        duk_ret_t readJs(duk_context *ctx) const;
        duk_ret_t updateJs(duk_context *ctx) const;
        void remove(const std::string &id) const;
        duk_ret_t countJs(duk_context *ctx) const;
        [[nodiscard]] MbScriptJson createMany(const MbScriptJson &records) const;
        [[nodiscard]] MbScriptJson updateMany(const MbScriptJson &records) const;
        [[nodiscard]] MbScriptJson removeMany(const MbScriptJson &ids) const;

    private:
        [[nodiscard]] MbEntity entity() const;

        /** Run @p fn on the entity without holding the script lock. */
        template<typename Fn>
        auto unlocked(Fn &&fn) const;

        const MantisBase *m_app;
        std::string m_name;
    };
} // namespace mb

#endif
