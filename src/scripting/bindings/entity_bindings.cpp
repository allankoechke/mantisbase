#include "../../../include/mantisbase/scripting/bindings.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../../include/mantisbase/mantisbase.h"
#include "../../../include/mantisbase/scripting/duk_json.h"
#include "../../../include/mantisbase/scripting/script_entity.h"

#include <dukglue/dukglue.h>

namespace mb {
    void registerEntityBindings(duk_context *ctx) {
        dukglue_register_method(ctx, &MantisBase::duk_entity, "entity");
        dukglue_register_method(ctx, &MantisBase::hasEntity, "hasEntity");

        dukglue_register_property(ctx, &MbScriptEntity::id, nullptr, "id");
        dukglue_register_property(ctx, &MbScriptEntity::name, nullptr, "name");
        dukglue_register_property(ctx, &MbScriptEntity::type, nullptr, "type");
        dukglue_register_method(ctx, &MbScriptEntity::schema, "schema");
        dukglue_register_method(ctx, &MbScriptEntity::fields, "fields");
        dukglue_register_method_varargs(ctx, &MbScriptEntity::createJs, "create");
        dukglue_register_method_varargs(ctx, &MbScriptEntity::listJs, "list");
        dukglue_register_method_varargs(ctx, &MbScriptEntity::listPageJs, "listPage");
        dukglue_register_method_varargs(ctx, &MbScriptEntity::readJs, "read");
        dukglue_register_method_varargs(ctx, &MbScriptEntity::updateJs, "update");
        dukglue_register_method(ctx, &MbScriptEntity::remove, "remove");
        dukglue_register_method_varargs(ctx, &MbScriptEntity::countJs, "count");
        dukglue_register_method(ctx, &MbScriptEntity::createMany, "createMany");
        dukglue_register_method(ctx, &MbScriptEntity::updateMany, "updateMany");
        dukglue_register_method(ctx, &MbScriptEntity::removeMany, "removeMany");
    }
}

#endif // MB_SCRIPTING_ENABLED
