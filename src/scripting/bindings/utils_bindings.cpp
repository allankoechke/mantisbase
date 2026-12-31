#include "../../../include/mantisbase/scripting/bindings.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../../include/mantisbase/scripting/script_lock.h"
#include "../../../include/mantisbase/utils/name_id.h"
#include "../../../include/mantisbase/utils/utils.h"

#include <duktape.h>
#include <dukglue/dukglue.h>

namespace mb {
    namespace {
        std::string hashPasswordJs(const std::string &password) {
            return withoutScriptLock([&] { return hashPassword(password); });
        }

        bool verifyPasswordJs(const std::string &password, const std::string &stored_hash) {
            return withoutScriptLock([&] { return verifyPassword(password, stored_hash); });
        }

        duk_ret_t decodeNameSqid_JSWrapper(duk_context *ctx) {
            const char *encoded = duk_require_string(ctx, 0);
            const auto name = decodeNameSqid(encoded ? encoded : "");
            if (!name) {
                duk_push_null(ctx);
                return 1;
            }
            duk_push_string(ctx, name->c_str());
            return 1;
        }
    }

    void registerUtilsBindings(duk_context *ctx) {
        dukglue_register_function(ctx, &generateTimeBasedId, "generateTimeBasedId");
        dukglue_register_function(ctx, &generateReadableTimeId, "generateReadableTimeId");
        dukglue_register_function(ctx, &generateShortId, "generateShortId");
        dukglue_register_function(ctx, &getEnvOrDefault, "getEnvOrDefault");
        dukglue_register_function(ctx, &sanitizeFilename_JSWrapper, "sanitizeFilename");
        dukglue_register_function(ctx, &hashPasswordJs, "hashPassword");
        dukglue_register_function(ctx, &verifyPasswordJs, "verifyPassword");
        dukglue_register_function(ctx, &isAllowedFileExtension, "isAllowedFileExtension");
        dukglue_register_function(ctx, &safeContentType, "safeContentType");
        dukglue_register_function(ctx, &strToBool, "strToBool");
        dukglue_register_function(ctx, &encodeNameSqid_JSWrapper, "encodeNameSqid");
        duk_push_c_function(ctx, decodeNameSqid_JSWrapper, 1);
        duk_put_global_string(ctx, "decodeNameSqid");

        duk_peval_string(ctx,
                         "utils = {"
                         "  generateTimeBasedId: generateTimeBasedId,"
                         "  generateReadableTimeId: generateReadableTimeId,"
                         "  generateShortId: generateShortId,"
                         "  getEnvOrDefault: getEnvOrDefault,"
                         "  sanitizeFilename: sanitizeFilename,"
                         "  hashPassword: hashPassword,"
                         "  verifyPassword: verifyPassword,"
                         "  isAllowedFileExtension: isAllowedFileExtension,"
                         "  safeContentType: safeContentType,"
                         "  strToBool: strToBool,"
                         "  encodeNameSqid: encodeNameSqid,"
                         "  decodeNameSqid: decodeNameSqid"
                         "};");
    }
}

#endif // MB_SCRIPTING_ENABLED
