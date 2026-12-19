#include "../../include/mantisbase/core/router.h"
#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/core/database.h"
#include "../../include/mantisbase/core/files.h"
#include "../../include/mantisbase/core/http.h"
#include "../../include/mantisbase/core/kv_store.h"
#include "../../include/mantisbase/core/metrics.h"

#include <drogon/drogon.h>
#include <trantor/net/EventLoop.h>

#include <exception>
#include <regex>
#include <thread>

namespace mb {
    std::string MbRouter::convertPathToDrogon(const std::string &httplib_path) {
        // Convert httplib path params /:param to Drogon format /{param}
        // Also handle regex patterns like R"(/mb(/.*)?)" -> /mb/{1}
        std::string result;
        result.reserve(httplib_path.size());

        for (size_t i = 0; i < httplib_path.size(); ++i) {
            if (httplib_path[i] == ':' && (i == 0 || httplib_path[i - 1] == '/')) {
                result += '{';
                ++i;
                while (i < httplib_path.size() && httplib_path[i] != '/') {
                    result += httplib_path[i];
                    ++i;
                }
                result += '}';
                if (i < httplib_path.size()) {
                    result += httplib_path[i];
                }
            } else {
                result += httplib_path[i];
            }
        }

        return result;
    }

    void MbRouter::executeMiddlewareChain(MbRequest &req, MbResponse &res, const MbRouteHandler *route) const {
        // Execute global pre-routing middlewares
        for (const auto &g_mw: m_preRoutingMiddlewares) {
            if (g_mw(req, res) == MbHandlerResponse::Handled) return;
        }

        // Execute route-specific middlewares
        if (route) {
            for (const auto &mw: route->middlewares) {
                if (mw(req, res) == MbHandlerResponse::Handled) return;
            }

            // Execute the handler
            route->handler(req, res);
        }

        // Post routing
        for (const auto &p_mw: m_postRoutingMiddlewares) {
            p_mw(req, res);
        }
    }

    void MbRouter::Get(const std::string &path, const MbHandlerFn &handler, const MbMiddlewares &middlewares) {
        logger().debug("Route Created", fmt::format("GET {}", path));
        m_routeRegistry.add("GET", path, handler, middlewares);
        registerDrogonHandler("GET", path);
    }

    void MbRouter::Post(const std::string &path, const MbHandlerFn &handler,
                      const MbMiddlewares &middlewares) {
        logger().debug("Route Created", fmt::format("POST {}", path));
        m_routeRegistry.add("POST", path, handler, middlewares);
        registerDrogonHandler("POST", path);
    }

    void MbRouter::Patch(const std::string &path, const MbHandlerFn &handler,
                       const MbMiddlewares &middlewares) {
        logger().debug("Route Created", fmt::format("PATCH {}", path));
        m_routeRegistry.add("PATCH", path, handler, middlewares);
        registerDrogonHandler("PATCH", path);
    }

    void MbRouter::Put(const std::string &path, const MbHandlerFn &handler,
                       const MbMiddlewares &middlewares) {
        logger().debug("Route Created", fmt::format("PUT {}", path));
        m_routeRegistry.add("PUT", path, handler, middlewares);
        registerDrogonHandler("PUT", path);
    }

    void MbRouter::Delete(const std::string &path, const MbHandlerFn &handler, const MbMiddlewares &middlewares) {
        logger().debug("Route Created", fmt::format("DELETE {}", path));
        m_routeRegistry.add("DELETE", path, handler, middlewares);
        registerDrogonHandler("DELETE", path);
    }

    void MbRouter::redirect(const std::string &initialPath, const std::string &destinationPath, int redirectStatus,
                          const std::vector<std::string> &constraints) const {
        logger().debug("Route Redirect Created", fmt::format("Redirect from {} to {}", initialPath, destinationPath));

        // Create callback handler
        auto _cb = [destinationPath, redirectStatus](const drogon::HttpRequestPtr &,
                                             std::function<void(const drogon::HttpResponsePtr &)> &&cb) {
            cb(drogon::HttpResponse::newRedirectionResponse(
                destinationPath, static_cast<drogon::HttpStatusCode>(redirectStatus)));
        };

        // Get constraint array
        const auto http_constraints = MbRouter::validateConstraints(constraints);

        // Register new path
        drogon::app().registerHandler(initialPath, std::move(_cb), http_constraints);
    }

    static drogon::HttpMethod toDrogonMethod(const std::string &method) {
        if (method == "GET") return drogon::Get;
        if (method == "POST") return drogon::Post;
        if (method == "PATCH") return drogon::Patch;
        if (method == "DELETE") return drogon::Delete;
        if (method == "PUT") return drogon::Put;
        if (method == "OPTIONS") return drogon::Options;
        return drogon::Get;
    }

    void MbRouter::markRunOffLoop(const std::string &method, const std::string &path) {
        m_routeRegistry.markRunOffLoop(method, path);
    }

    void MbRouter::registerDrogonHandler(const std::string &method, const std::string &path) const {
        const auto drogon_path = convertPathToDrogon(path);
        const auto drogon_method = toDrogonMethod(method);

        auto handler = [
                    this,
                    _method = std::string(method),
                    _path = std::string(path)
                ](
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
            auto serve = [this, _method, _path, req]() -> drogon::HttpResponsePtr {
            struct InflightGuard {
                InflightGuard() { metricsAddInflight(1); }
                ~InflightGuard() { metricsAddInflight(-1); }
                InflightGuard(const InflightGuard &) = delete;
                InflightGuard &operator=(const InflightGuard &) = delete;
            } inflight;
            (void)inflight;

            MbRequest ma_req{mbApp(), req};
            MbResponse ma_res{mbApp()};
            const auto started = std::chrono::steady_clock::now();
            struct RequestObservation {
                std::string method;
                std::string route;
                const MbResponse *response = nullptr;
                std::chrono::steady_clock::time_point started;
                ~RequestObservation() {
                    if (route == "/api/v1/metrics" || response == nullptr)
                        return;
                    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - started).count();
                    metricsObserveHttp(method, route, response->getStatus(),
                                       ns > 0 ? static_cast<std::uint64_t>(ns) : 0);
                }
            } observation{_method, _path, &ma_res, started};
            (void)observation;

            const auto param_names = req->getRoutingParameters();

            // Extract path params from the matched path
            // Drogon stores them as positional params in the matched pattern
            if (!param_names.empty()) {
                // Parse path params by comparing actual path with pattern
                const auto actual_parts = splitString(std::string(req->path()), "/");
                const auto pattern_parts = splitString(_path, "/");

                for (size_t i = 0; i < pattern_parts.size() && i < actual_parts.size(); ++i) {
                    const std::string &token = pattern_parts[i];
                    if (token.empty())
                        continue;
                    // Routes are stored as registered. `:id` is the httplib
                    // form; `{id}` is already Drogon's form (and what the
                    // Python bindings register).
                    std::string name;
                    if (token.front() == ':')
                        name = token.substr(1);
                    else if (token.size() >= 2 && token.front() == '{' && token.back() == '}')
                        name = token.substr(1, token.size() - 2);
                    const auto colon = name.find(':');
                    if (colon != std::string::npos)
                        name.resize(colon);
                    if (!name.empty())
                        ma_req.setPathParam(name, actual_parts[i]);
                }
            }

            const auto route = m_routeRegistry.find(_method, _path);
            if (!route) {
                json response;
                response["status"] = 404;
                response["error"] = std::format("{} {} Route Not Found", _method, _path);
                response["data"] = json::object();
                ma_res.sendJSON(404, response);
                return ma_res.drogonResponse();
            }

            executeMiddlewareChain(ma_req, ma_res, route);
            return ma_res.drogonResponse();
            };

            const auto *registered = m_routeRegistry.find(_method, _path);
            if (registered != nullptr && registered->runOffLoop) {
                auto *io_loop = trantor::EventLoop::getEventLoopOfCurrentThread();
                std::thread([serve, callback = std::move(callback), io_loop]() mutable {
                    drogon::HttpResponsePtr response;
                    try {
                        response = serve();
                    } catch (const std::exception &ex) {
                        response = drogon::HttpResponse::newHttpResponse();
                        response->setStatusCode(drogon::k500InternalServerError);
                        response->setContentTypeCode(drogon::CT_TEXT_PLAIN);
                        response->setBody(ex.what());
                    }
                    if (!response) {
                        response = drogon::HttpResponse::newHttpResponse();
                        response->setStatusCode(drogon::k500InternalServerError);
                    }
                    if (io_loop != nullptr) {
                        io_loop->queueInLoop([callback = std::move(callback), response]() {
                            callback(response);
                        });
                        return;
                    }
                    callback(response);
                }).detach();
                return;
            }

            callback(serve());
        };

        drogon::app().registerHandler(drogon_path, std::move(handler), {drogon_method});
    }
}
