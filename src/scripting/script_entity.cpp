#include "../../include/mantisbase/scripting/script_entity.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../include/mantisbase/core/exceptions.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/scripting/duk_json.h"
#include "../../include/mantisbase/scripting/script_lock.h"

#include <duktape.h>

namespace mb {
    namespace {
        json recordsToJson(const Records &records) {
            json out = json::array();
            for (const auto &record: records) {
                out.push_back(record);
            }
            return out;
        }

        json optsOrEmpty(const MbScriptJson &opts) {
            return opts.value.is_object() ? opts.value : json::object();
        }

        MbScriptJson readJsonArg(duk_context *ctx, duk_idx_t idx) {
            if (duk_is_null_or_undefined(ctx, idx)) {
                return MbScriptJson(json::object());
            }
            return dukglue::types::DukType<MbScriptJson>::read<MbScriptJson>(ctx, idx);
        }

        duk_ret_t pushJson(duk_context *ctx, const MbScriptJson &value) {
            dukglue::types::DukType<MbScriptJson>::push<MbScriptJson>(ctx, value);
            return 1;
        }

        duk_ret_t failJs(duk_context *ctx, const std::exception &e) {
            return duk_error(ctx, DUK_ERR_ERROR, "%s", e.what());
        }
    }

    MbScriptEntity::MbScriptEntity(const MantisBase &app, std::string name)
        : m_app(&app), m_name(std::move(name)) {}

    MbEntity MbScriptEntity::entity() const {
        return m_app->entity(m_name);
    }

    template<typename Fn>
    auto MbScriptEntity::unlocked(Fn &&fn) const {
        // Copy before releasing the script lock: another call may collect this
        // handle while the database work is still running.
        const MbScriptEntity handle = *this;
        return withoutScriptLock([&]() -> decltype(auto) {
            auto target = handle.entity();
            return fn(target);
        });
    }

    std::string MbScriptEntity::id() const { return entity().id(); }
    std::string MbScriptEntity::name() const { return entity().name(); }
    std::string MbScriptEntity::type() const { return entity().type(); }

    MbScriptJson MbScriptEntity::schema() const {
        return MbScriptJson(entity().schema());
    }

    MbScriptJson MbScriptEntity::fields() const {
        return MbScriptJson(json(entity().fields()));
    }

    duk_ret_t MbScriptEntity::createJs(duk_context *ctx) const {
        try {
            const auto record = readJsonArg(ctx, 0);
            const auto opts = duk_get_top(ctx) >= 2 ? readJsonArg(ctx, 1) : MbScriptJson(json::object());
            return pushJson(ctx, MbScriptJson(unlocked([&](auto &e) { return e.create(record.value, optsOrEmpty(opts)); })));
        } catch (const std::exception &e) {
            return failJs(ctx, e);
        }
    }

    duk_ret_t MbScriptEntity::listJs(duk_context *ctx) const {
        try {
            const auto opts = duk_get_top(ctx) >= 1 ? readJsonArg(ctx, 0) : MbScriptJson(json::object());
            return pushJson(ctx, MbScriptJson(recordsToJson(unlocked([&](auto &e) { return e.list(optsOrEmpty(opts)); }))));
        } catch (const std::exception &e) {
            return failJs(ctx, e);
        }
    }

    duk_ret_t MbScriptEntity::listPageJs(duk_context *ctx) const {
        try {
            const auto opts = duk_get_top(ctx) >= 1 ? readJsonArg(ctx, 0) : MbScriptJson(json::object());
            const auto page = unlocked([&](auto &e) { return e.listPage(optsOrEmpty(opts)); });
            return pushJson(ctx, MbScriptJson(json{{"items", recordsToJson(page.items)}, {"has_more", page.has_more}}));
        } catch (const std::exception &e) {
            return failJs(ctx, e);
        }
    }

    duk_ret_t MbScriptEntity::readJs(duk_context *ctx) const {
        try {
            const std::string id = duk_require_string(ctx, 0);
            const auto opts = duk_get_top(ctx) >= 2 ? readJsonArg(ctx, 1) : MbScriptJson(json::object());
            const auto record = unlocked([&](auto &e) { return e.read(id, optsOrEmpty(opts)); });
            if (!record.has_value()) {
                duk_push_null(ctx);
                return 1;
            }
            return pushJson(ctx, MbScriptJson(*record));
        } catch (const std::exception &e) {
            return failJs(ctx, e);
        }
    }

    duk_ret_t MbScriptEntity::updateJs(duk_context *ctx) const {
        try {
            const std::string id = duk_require_string(ctx, 0);
            const auto data = readJsonArg(ctx, 1);
            const auto opts = duk_get_top(ctx) >= 3 ? readJsonArg(ctx, 2) : MbScriptJson(json::object());
            return pushJson(ctx, MbScriptJson(unlocked([&](auto &e) { return e.update(id, data.value, optsOrEmpty(opts)); })));
        } catch (const std::exception &e) {
            return failJs(ctx, e);
        }
    }

    void MbScriptEntity::remove(const std::string &id) const {
        unlocked([&](auto &e) { return e.remove(id); });
    }

    duk_ret_t MbScriptEntity::countJs(duk_context *ctx) const {
        try {
            const auto filter = duk_get_top(ctx) >= 1 ? readJsonArg(ctx, 0) : MbScriptJson(json::object());
            const auto count = unlocked([&](auto &e) { return e.countRecords(optsOrEmpty(filter)); });
            duk_push_int(ctx, count);
            return 1;
        } catch (const std::exception &e) {
            return failJs(ctx, e);
        }
    }

    MbScriptJson MbScriptEntity::createMany(const MbScriptJson &records) const {
        return MbScriptJson(unlocked([&](auto &e) { return e.createMany(records.value); }));
    }

    MbScriptJson MbScriptEntity::updateMany(const MbScriptJson &records) const {
        return MbScriptJson(unlocked([&](auto &e) { return e.updateMany(records.value); }));
    }

    MbScriptJson MbScriptEntity::removeMany(const MbScriptJson &ids) const {
        return MbScriptJson(unlocked([&](auto &e) { return e.removeMany(ids.value); }));
    }
} // namespace mb

#endif // MB_SCRIPTING_ENABLED
