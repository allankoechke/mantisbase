#ifndef MANTISBASE_HTTP_CLIENT_H
#define MANTISBASE_HTTP_CLIENT_H

#include <string>

namespace mb {
    struct OutboundResponse {
        int status = 0;
        std::string body;
    };

    /// Blocking HTTP(S) request for JSON over the wolfSSL client in update.cpp.
    /// Drogon is built without TLS. An empty `form` sends GET, anything else
    /// POSTs it url-encoded. Redirects are not followed. Throws on transport errors.
    OutboundResponse sendOutboundRequest(const std::string &url, const std::string &form, double timeout);
}

#endif
