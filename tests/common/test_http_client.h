#ifndef MANTISBASE_TEST_HTTP_CLIENT_H
#define MANTISBASE_TEST_HTTP_CLIENT_H

#include <string>
#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <sstream>
#include <vector>
#include <utility>
#include <future>
#include <drogon/HttpClient.h>
#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <trantor/net/EventLoopThread.h>

namespace TestHttp {
    using Headers = std::vector<std::pair<std::string, std::string> >;

    struct Response {
        int status = 0;
        std::string body;
        std::map<std::string, std::string> headers;

        explicit operator bool() const { return status > 0; }

        /// Case-insensitive header lookup (Drogon normalizes names to lowercase).
        [[nodiscard]] std::string header(const std::string &name) const {
            auto lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const auto it = headers.find(lower);
            return it != headers.end() ? it->second : std::string{};
        }
    };

    struct MultipartFile {
        std::string field;
        std::string filename;
        std::string content;
        std::string content_type = "application/octet-stream";
    };

    inline std::pair<std::string, std::string> buildMultipart(
        const std::vector<std::pair<std::string, std::string>> &fields,
        const std::vector<MultipartFile> &files) {
        const std::string boundary = "----MantisTestBoundary7MA4YWxkTrZu0gW";
        std::ostringstream body;
        for (const auto &[name, value]: fields) {
            body << "--" << boundary << "\r\n"
                 << "Content-Disposition: form-data; name=\"" << name << "\"\r\n\r\n"
                 << value << "\r\n";
        }
        for (const auto &file: files) {
            body << "--" << boundary << "\r\n"
                 << "Content-Disposition: form-data; name=\"" << file.field
                 << "\"; filename=\"" << file.filename << "\"\r\n"
                 << "Content-Type: " << file.content_type << "\r\n\r\n"
                 << file.content << "\r\n";
        }
        body << "--" << boundary << "--\r\n";
        return {body.str(), "multipart/form-data; boundary=" + boundary};
    }

    class Client {
    public:
        Client(const std::string &host, int port)
            : host_(host), port_(port) {
            loopThread_.run();
            auto url = "http://" + host + ":" + std::to_string(port);
            client_ = drogon::HttpClient::newHttpClient(url, loopThread_.getLoop());
            client_->setUserAgent("MantisBase-Test/1.0");
        }

        ~Client() { shutdown(); }

        void shutdown() {
            if (!client_) {
                return;
            }

            if (auto *loop = loopThread_.getLoop()) {
                std::promise<void> done;
                auto doneFuture = done.get_future();
                loop->runInLoop([this, &done]() {
                    client_.reset();
                    done.set_value();
                });
                doneFuture.wait();
            } else {
                client_.reset();
            }
        }

        void set_connection_timeout(int sec, int usec) {
            // Drogon client handles timeouts differently
            (void) sec;
            (void) usec;
        }

        void set_read_timeout(int sec, int usec) {
            // Drogon client handles timeouts differently
            (void) sec;
            (void) usec;
        }

        std::unique_ptr<Response> Get(const std::string &path,
                                      const Headers &headers = {},
                                      double timeoutSec = 10.0) {
            return sendRequest(drogon::Get, path, headers, "", "", timeoutSec);
        }

        std::unique_ptr<Response> Post(const std::string &path,
                                       const std::string &body,
                                       const std::string &content_type) {
            return sendRequest(drogon::Post, path, {}, body, content_type);
        }

        std::unique_ptr<Response> Post(const std::string &path,
                                       const Headers &headers,
                                       const std::string &body,
                                       const std::string &content_type) {
            return sendRequest(drogon::Post, path, headers, body, content_type);
        }

        std::unique_ptr<Response> Patch(const std::string &path,
                                        const Headers &headers,
                                        const std::string &body,
                                        const std::string &content_type) {
            return sendRequest(drogon::Patch, path, headers, body, content_type);
        }

        std::unique_ptr<Response> Put(const std::string &path,
                                      const Headers &headers,
                                      const std::string &body,
                                      const std::string &content_type) {
            return sendRequest(drogon::Put, path, headers, body, content_type);
        }

        std::unique_ptr<Response> Delete(const std::string &path,
                                         const Headers &headers = {}) {
            return sendRequest(drogon::Delete, path, headers);
        }

        std::unique_ptr<Response> Delete(const std::string &path,
                                         const std::string &body,
                                         const std::string &content_type) {
            return sendRequest(drogon::Delete, path, {}, body, content_type);
        }

        std::unique_ptr<Response> Delete(const std::string &path,
                                         const Headers &headers,
                                         const std::string &body,
                                         const std::string &content_type) {
            return sendRequest(drogon::Delete, path, headers, body, content_type);
        }

    private:
        std::unique_ptr<Response> sendRequest(drogon::HttpMethod method,
                                              const std::string &path,
                                              const Headers &headers,
                                              const std::string &body = "",
                                              const std::string &content_type = "",
                                              double timeoutSec = 10.0) {
            const auto req = drogon::HttpRequest::newHttpRequest();
            req->setMethod(method);
            req->setPath(path);

            for (const auto &[key, value]: headers) {
                req->addHeader(key, value);
            }

            if (!body.empty()) {
                req->setBody(body);
                if (!content_type.empty()) {
                    req->setContentTypeString(content_type);
                }
            }

            auto promise = std::make_shared<std::promise<std::unique_ptr<Response> > >();
            auto future = promise->get_future();

            client_->sendRequest(req, [promise](drogon::ReqResult result,
                                                const drogon::HttpResponsePtr &resp) {
                auto r = std::make_unique<Response>();
                if (result == drogon::ReqResult::Ok && resp) {
                    r->status = static_cast<int>(resp->statusCode());
                    r->body = std::string(resp->body());
                    for (const auto &[key, value]: resp->headers()) {
                        auto lower = key;
                        std::transform(lower.begin(), lower.end(), lower.begin(),
                                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                        r->headers.emplace(std::move(lower), value);
                    }
                }
                promise->set_value(std::move(r));
            }, timeoutSec);

            return future.get();
        }

        std::string host_;
        int port_;
        trantor::EventLoopThread loopThread_;
        drogon::HttpClientPtr client_;
    };
} // namespace TestHttp

#endif // MANTISBASE_TEST_HTTP_CLIENT_H
