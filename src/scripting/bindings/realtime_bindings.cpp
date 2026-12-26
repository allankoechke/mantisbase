#include "../../../include/mantisbase/scripting/bindings.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../../include/mantisbase/core/realtime.h"
#include "../../../include/mantisbase/core/router.h"
#include "../../../include/mantisbase/scripting/duk_json.h"

#include <dukglue/dukglue.h>

namespace mb {
    void registerRealtimeBindings(duk_context *ctx) {
        dukglue_register_method(ctx, &MbRealtimeDB::notifyChange, "notifyChange");
        dukglue_register_method(
            ctx,
            static_cast<void (MbRealtimeDB::*)(const std::string &) const>(&MbRealtimeDB::addDbHooks),
            "addDbHooks");
        dukglue_register_method(
            ctx,
            static_cast<void (MbRealtimeDB::*)(const std::string &) const>(&MbRealtimeDB::dropDbHooks),
            "dropDbHooks");
        dukglue_register_method(ctx, &MbRouter::broadcastChangeJson, "broadcastChange");
        dukglue_register_method(ctx, &MbRealtimeDB::createChannelJs, "createChannel");
        dukglue_register_method(ctx, &MbRealtimeDB::publishChannelJs, "publishChannel");
        dukglue_register_method(ctx, &MbRealtimeDB::deleteChannelJs, "deleteChannel");
    }
}

#endif // MB_SCRIPTING_ENABLED
