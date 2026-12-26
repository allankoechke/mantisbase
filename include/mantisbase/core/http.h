/**
 * @file http.h
 * @brief HTTP request/response wrappers with unified body handling.
 *
 * @ref MbRequest and @ref MbResponse wrap Drogon types and expose MantisBase
 * conventions: per-request attributes via `set()`/`get()`, auth helpers, and JSON
 * envelope responses via @ref MbResponse::sendJSON.
 */

#ifndef MB_HTTP_H
#define MB_HTTP_H

#include "exceptions.h"
#include "models/entity.h"
#include "types.h"

#ifdef MB_SCRIPTING_ENABLED
#include <dukglue/dukglue.h>
#include "../scripting/script_json.h"
#endif

#include "context_store.h"
#include "../utils/utils.h"
#include <fstream>
#include <unordered_map>
#include <vector>
#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>

namespace mb {
    class MantisBase; // forward declaration; MbRequest holds a reference to it

    /** Single field from a parsed `multipart/form-data` body. */
    struct MANTISBASE_API MbFormDataItem {
        std::string name;
        std::string content;
        std::string filename;
        std::string content_type;
    };

#ifdef MB_SCRIPTING_ENABLED
    /** Duktape bindings for the JS `console` object in server scripts. */
    class MANTISBASE_API MbDuktapeImpl {
    public:
        static duk_ret_t nativeConsoleInfo(duk_context *ctx);
        static duk_ret_t nativeConsoleTrace(duk_context *ctx);
        static duk_ret_t nativeConsoleTable(duk_context *ctx);
    };

    /** Fire Duktape lifecycle hooks for server start and record mutations. */
    class MANTISBASE_API MbScriptingHooks {
    public:
        static void fireOnServerStart(duk_context *ctx);
        static void fireOnServerShutdown(duk_context *ctx);
        static void fireOnRecordCreated(duk_context *ctx, const std::string &entity, const std::string &recordId);
        static void fireOnRecordUpdated(duk_context *ctx, const std::string &entity, const std::string &recordId);
    };
#endif

    /**
     * @brief HTTP request wrapper bound to a @ref MantisBase instance.
     *
     * Per-request attributes (`auth`, `verification`, etc.) are stored on the
     * underlying Drogon request via `set()` / `get()`, not a global context.
     * Use `mbApp()` (from @ref MbAppMixin) to reach application services.
     */
    class MANTISBASE_API MbRequest: public MbAppMixin {
        drogon::HttpRequestPtr m_req;
        std::unordered_map<std::string, std::string> m_pathParams;

        /// Lazily-parsed, cached request body. bodyAsJson() is called
        /// several times per request (access-rule evaluation, then the
        /// handler), so the body is parsed once and reused.
        mutable std::optional<std::pair<nlohmann::json, std::string>> m_bodyJsonCache;

        /// Unified body state: parsed once on first access via
        /// ensureBodyParsed(), then reused by jsonBody()/formData()/
        /// parseFormDataToEntity()/writeFiles().
        mutable bool m_bodyParsed = false;
        mutable std::vector<MbFormDataItem> m_formData;
        /// JSON requests: parsed body. Multipart: empty until
        /// parseFormDataToEntity() maps the form fields.
        mutable json m_unifiedJson = json::object();
        /// File field metadata keyed by form field name (multipart only).
        mutable json m_filesMetadata = json::object();

    public:
        explicit MbRequest(const MantisBase& app, drogon::HttpRequestPtr _req);

        /** Set a single route path parameter (e.g. `:id`). */
        void setPathParam(const std::string &key, const std::string &value);
        /** Replace all route path parameters. */
        void setPathParams(const std::unordered_map<std::string, std::string> &params);

        [[nodiscard]] std::string method() const;
        [[nodiscard]] std::string path() const;
        [[nodiscard]] std::string body() const;
        [[nodiscard]] std::string remoteAddr() const;
        [[nodiscard]] int remotePort() const;
        [[nodiscard]] std::string localAddr() const;
        [[nodiscard]] int localPort() const;

        [[nodiscard]] bool hasHeader(const std::string &key) const;
        [[nodiscard]] std::string headerValue(const std::string &key, const std::string& def = "") const;

        [[nodiscard]] bool hasQueryParam(const std::string &key) const;
        [[nodiscard]] std::string queryParamValue(const std::string &key) const;

        [[nodiscard]] bool hasPathParams() const;
        [[nodiscard]] bool hasPathParam(const std::string &key) const;
        [[nodiscard]] std::string pathParamValue(const std::string &key) const;

        /** @return `true` when `Content-Type` is `multipart/form-data`. */
        [[nodiscard]] bool isMultipartFormData() const;

        /** Register request accessor methods on the Duktape `req` object. */
        static void registerDuktapeMethods();

        /** @return `true` if a per-request attribute exists on the Drogon request. */
        [[nodiscard]] bool hasKey(const std::string &key) const;

        /** @return Bearer token from the Authorization header, or empty. */
        [[nodiscard]] std::string bearerTokenAuth() const;

        [[nodiscard]] std::string cookieValue(const std::string &key) const;

        /** Bearer token if present, otherwise the auth cookie value. */
        [[nodiscard]] std::string resolveAuthToken() const;

        /**
         * @brief Parse and cache the JSON request body.
         * @return `{body, error}` — error non-empty on parse failure.
         */
        [[nodiscard]] std::pair<nlohmann::json, std::string> bodyAsJson() const;

        /** @return Underlying Drogon request pointer. */
        [[nodiscard]] const drogon::HttpRequestPtr& drogonRequest() const;

        /** @return `true` when the request auth block is guest/unauthenticated. */
        [[nodiscard]] bool isGuestAuth();

        /** @return `true` when the request auth block is an admin session. */
        [[nodiscard]] bool isAdminAuth();

        /** @return `true` when the request auth block is a regular user session. */
        [[nodiscard]] bool isUserAuth();

        /**
         * @brief Unified parsed request body (lazy, parsed once per request).
         *
         * This is the single body entry point for `(req, res)` handlers on
         * PUT/PATCH/POST, covering both JSON and multipart/file-upload bodies.
         *
         * JSON requests: the parsed body; throws `MbException(400)` on
         * malformed JSON. Multipart requests: empty until
         * parseFormDataToEntity() maps the form fields onto an entity.
         *
         * For a non-throwing parse use bodyAsJson().
         */
        [[nodiscard]] const json &jsonBody() const;

        /** Multipart parts (text + file fields). Empty for non-multipart bodies. */
        [[nodiscard]] const std::vector<MbFormDataItem> &formData() const;

        /** File field metadata keyed by form field name (after parseFormDataToEntity). */
        [[nodiscard]] const json &filesMetadata() const;

        /** Map parsed multipart form fields onto an entity for create/update (no-op for JSON). */
        void parseFormDataToEntity(const MbEntity &entity) const;

        /**
         * @brief Apply PocketBase-style `field+` / `field-` file modifiers.
         *
         * Omitting a file field leaves stored names unchanged. `field+` appends,
         * `field-` removes listed names, and `[]` or `null` clears the field.
         */
        void applyFileFieldModifiers(const MbEntity &entity, const json &existing = json::object()) const;

        /** Persist uploaded files for `entity_name` using stored metadata (no-op for JSON). */
        void writeFiles(const std::string &entity_name) const;

        /** Remove files written by @ref writeFiles on validation failure. */
        void undoWrittenFiles(const std::string &entity_name) const;

        /** Stable hash of multipart metadata for deduplication checks. */
        static std::string hashMultipartMetadata(const MbFormDataItem &data);

        /** Store a per-request attribute on the underlying Drogon request. */
        template<typename T>
        void set(const std::string &key, T value) {
            m_req->attributes()->insert(key, value);
        }

#ifdef MB_SCRIPTING_ENABLED
        DukValue get_duk(const std::string &key) const;
        DukValue getOr_duk(const std::string &key, const DukValue &default_value) const;
        void set_duk(const std::string &key, const DukValue &value);
        [[nodiscard]] MbScriptJson jsonJs() const;
        [[nodiscard]] MbScriptJson formDataJs() const;
        [[nodiscard]] MbScriptJson filesMetadataJs() const;
        void parseFormJs(const std::string &entity_name) const;
        duk_ret_t applyFileFieldModifiersJs(duk_context *ctx) const;
#endif

        /** Get a per-request attribute, inserting `default_value` if missing. */
        template<typename T>
        const T &get(const std::string &key, T default_value) {
            if (!m_req->attributes()->find(key)) {
                m_req->attributes()->insert(key, std::any(std::move(default_value)));
            }
            return m_req->attributes()->get<T>(key);
        }

    private:
        void ensureBodyParsed() const;
        void readMultipart() const;
        void readJSON() const;
        static json valueFromType(const std::string &type, const std::string &value);
    };

    /**
     * @brief HTTP response wrapper bound to a @ref MantisBase instance.
     *
     * Constructed by the router for each request; use `sendJSON()`, `send()`,
     * or header helpers to build the outgoing response.
     */
    class MANTISBASE_API MbResponse: public MbAppMixin {
        drogon::HttpResponsePtr m_res;

    public:
        explicit MbResponse(const MantisBase& app);

        ~MbResponse() = default;

        /** @return Underlying Drogon response pointer. */
        [[nodiscard]] const drogon::HttpResponsePtr& drogonResponse() const;

        [[nodiscard]] int getStatus() const;
        /** Set HTTP status code. */
        void setStatus(int s) const;

        [[nodiscard]] std::string version() const;

        [[nodiscard]] std::string body() const;
        void setBody(const std::string &b); ///> NOTE: dukglue expects non-const function
        [[nodiscard]] std::string location() const;
        void setLocation(const std::string &b) const;

        [[nodiscard]] bool hasHeader(const std::string &key) const;
        [[nodiscard]] std::string headerValue(const std::string &key, const std::string& def = "") const;

        void setHeader(const std::string &key, const std::string &val) const;

        /** Set the HttpOnly auth cookie used by login/refresh handlers. */
        void setAuthTokenCookie(const std::string &token, int max_age_seconds) const;
        /** Clear the HttpOnly auth cookie. */
        void clearAuthTokenCookie() const;

        /** Set `Location` header and status for redirects. */
        void setRedirect(const std::string &url, int status = 302) const;

        /** Set response body with explicit content type. */
        void setContent(const char *s, size_t n, const std::string &content_type) const;
        void setContent(const std::string &s, const std::string &content_type) const;
        void setContent(std::string &&s, const std::string &content_type) const;

        /** Stream a file from disk as the response body. */
        void setFileContent(const std::string &path, const std::string &content_type) const;
        void setFileContent(const std::string &path) const;

        /** Send response with status, body, and content type. */
        void send(int statusCode, const std::string &data = "", const std::string &content_type = "text/plain") const;

        /** Send the standard MantisBase JSON envelope `{ status, error, data }`. */
        void sendJSON(int statusCode = 200, const json &data = json::object()) const;
#ifdef MB_SCRIPTING_ENABLED
        /** Send JSON envelope from a Duktape value. */
        void sendJson(int statusCode, const DukValue &data) const;
#endif
        /** Send plain-text body. */
        void sendText(int statusCode = 200, const std::string &data = "") const;
        /** Send HTML body. */
        void sendHtml(int statusCode = 200, const std::string &data = "") const;
        /** Send empty body (default 204 No Content). */
        void sendEmpty(int statusCode = 204) const;

        /** Register response helper methods on the Duktape `res` object. */
        static void registerDuktapeMethods();
    };

} // mb

#endif //MB_HTTP_H
