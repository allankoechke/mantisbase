#include "../../../include/mantisbase/scripting/bindings.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../../include/mantisbase/core/exceptions.h"
#include "../../../include/mantisbase/mantisbase.h"
#include "../../../include/mantisbase/scripting/duk_json.h"
#include "../../../include/mantisbase/scripting/migration_schemas.h"
#include "../../../include/mantisbase/scripting/scripting_engine.h"

#include <dukglue/dukglue.h>
#include <duktape.h>

namespace mb {
    namespace {
        duk_ret_t jsMigrate(duk_context *ctx) {
            auto *engine = MbScriptingEngine::active();
            if (!engine)
                return duk_error(ctx, DUK_ERR_ERROR, "migrate() is only available while loading a migration file");

            if (!duk_is_callable(ctx, 0))
                return duk_error(ctx, DUK_ERR_TYPE_ERROR, "migrate(up, down?) expects an up function");

            duk_dup(ctx, 0);
            engine->setMigrationUp(DukValue::take_from_stack(ctx));

            if (duk_get_top(ctx) >= 2 && !duk_is_null_or_undefined(ctx, 1)) {
                if (!duk_is_callable(ctx, 1))
                    return duk_error(ctx, DUK_ERR_TYPE_ERROR, "migrate() down argument must be a function");
                duk_dup(ctx, 1);
                engine->setMigrationDown(DukValue::take_from_stack(ctx));
            } else {
                engine->clearMigrationDown();
            }
            return 0;
        }
    }

    void registerMigrationBindings(duk_context *ctx, MbMigrationSchemas *schemas) {
        dukglue_register_method(ctx, &MbMigrationSchemas::create, "create");
        dukglue_register_method(ctx, &MbMigrationSchemas::update, "update");
        dukglue_register_method(ctx, &MbMigrationSchemas::drop, "drop");
        dukglue_register_property(ctx, &MantisBase::duk_schemas, nullptr, "schemas");
        (void) schemas;

        duk_push_c_function(ctx, jsMigrate, DUK_VARARGS);
        duk_put_global_string(ctx, "migrate");
    }
}

#endif // MB_SCRIPTING_ENABLED
