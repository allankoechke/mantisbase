#include "../../../include/mantisbase/scripting/bindings.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../../include/mantisbase/scripting/http_client.h"
#include "../../../include/mantisbase/scripting/duk_json.h"

#include <dukglue/dukglue.h>

namespace mb {
    void registerHttpBindings(duk_context *ctx, MbHttp *http) {
        dukglue_register_global(ctx, http, "requests");

        dukglue_register_method(ctx, &MbScriptWebSocket::connected, "connected");
        dukglue_register_method(ctx, &MbScriptWebSocket::error, "error");
        dukglue_register_method(ctx, &MbScriptWebSocket::send, "send");
        dukglue_register_method(ctx, &MbScriptWebSocket::sendJson, "sendJson");
        dukglue_register_method_varargs(ctx, &MbScriptWebSocket::receive, "receive");
        dukglue_register_method(ctx, &MbScriptWebSocket::close, "close");

        dukglue_register_method(ctx, &MbScriptEventSource::error, "error");
        dukglue_register_method_varargs(ctx, &MbScriptEventSource::next, "next");
        dukglue_register_method(ctx, &MbScriptEventSource::close, "close");

        dukglue_register_method_varargs(ctx, &MbHttp::fetch, "fetch");
        dukglue_register_method_varargs(ctx, &MbHttp::get, "get");
        dukglue_register_method_varargs(ctx, &MbHttp::post, "post");
        dukglue_register_method_varargs(ctx, &MbHttp::put, "put");
        dukglue_register_method_varargs(ctx, &MbHttp::patch, "patch");
        dukglue_register_method_varargs(ctx, &MbHttp::httpDelete, "delete");
        dukglue_register_method_varargs(ctx, &MbHttp::httpDelete, "del");
        dukglue_register_method_varargs(ctx, &MbHttp::download, "download");
        dukglue_register_method_varargs(ctx, &MbHttp::upload, "upload");
        dukglue_register_method_varargs(ctx, &MbHttp::webSocket, "webSocket");
        dukglue_register_method_varargs(ctx, &MbHttp::eventSource, "eventSource");
    }
}

#endif // MB_SCRIPTING_ENABLED
