#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <soci/soci.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <ctime>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

#include "../common/test_config.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"
#include "mantisbase/utils/crypto_utils.h"

namespace {

using json = nlohmann::json;

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kInvalidSocket = INVALID_SOCKET;
void closeSocket(Socket fd) { closesocket(fd); }
#else
using Socket = int;
constexpr Socket kInvalidSocket = -1;
void closeSocket(Socket fd) { ::close(fd); }
#endif

const std::string kClientId = "test-client";
const std::string kClientSecret = "test-client-secret-for-hs256-signing";
const std::string kEntity = "oauth_users";
const std::string kProvider = "fakeidp";

std::string urlDecode(const std::string &in) {
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            out.push_back(static_cast<char>(std::stoi(in.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(in[i] == '+' ? ' ' : in[i]);
        }
    }
    return out;
}

std::map<std::string, std::string> parseQuery(const std::string &query) {
    std::map<std::string, std::string> out;
    std::size_t start = 0;
    while (start < query.size()) {
        auto end = query.find('&', start);
        if (end == std::string::npos)
            end = query.size();
        const auto pair = query.substr(start, end - start);
        if (const auto eq = pair.find('='); eq != std::string::npos)
            out[urlDecode(pair.substr(0, eq))] = urlDecode(pair.substr(eq + 1));
        start = end + 1;
    }
    return out;
}

std::string sha256(const std::string &data) {
    const auto hex = mb::sha256Hex(data);
    std::string out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
        out.push_back(static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    return out;
}

/// HS256 JWT built on the exported helpers, so the test needs no crypto library.
std::string signHs256(const json &claims, std::string key) {
    const auto input = mb::base64UrlEncode(json{{"alg", "HS256"}, {"typ", "JWT"}}.dump()) + "." +
                       mb::base64UrlEncode(claims.dump());
    if (key.size() > 64)
        key = sha256(key);
    key.resize(64, '\0');
    std::string inner(64, '\0'), outer(64, '\0');
    for (std::size_t i = 0; i < 64; ++i) {
        inner[i] = static_cast<char>(key[i] ^ 0x36);
        outer[i] = static_cast<char>(key[i] ^ 0x5c);
    }
    return input + "." + mb::base64UrlEncode(sha256(outer + sha256(inner + input)));
}

// Throwaway RSA key: only the public modulus and pre-signed tokens are kept.
const std::string kRsaModulus =
    "l0o0SRr6IDEFjUlMuWzMyqkI_K354MUdDmelmBcQoEeGBKUtMDhmdwPzV3rrg0HHkGxVVc3pT7UGQIQTVRKxREN55TULSoJp"
    "LmVH2pbaoC6QSFNLoQxv6dohMuc1AjjBcvUbv7MX6-I4rJvYrwT511VtBNAiEs4Y2Ujq0n4hfVltxY-PIcDNkC8U6uapFF1i"
    "mxSlwhU25J5sD2_eDDi0Zsac2_zhiJcwIgEZ14CJjg2nRAJKrAnQWgPWwqviwJAMqqCNES8EBAwisWTZtQpyqUqvtzMwwGI4"
    "ofYOMEoaM3m9nmW6h7az70udMDBF9uoKHv7p18PTpGELZDsribP4vw";
const std::string kRsaToken =
    "eyJhbGciOiAiUlMyNTYiLCAidHlwIjogIkpXVCIsICJraWQiOiAia2lkLTEifQ.eyJzdWIiOiAicnNhLXN1YiIsICJhdWQiO"
    "iAidGVzdC1jbGllbnQiLCAiZW1haWwiOiAicnNhQGV4YW1wbGUuY29tIiwgImVtYWlsX3ZlcmlmaWVkIjogdHJ1ZSwgIm5hb"
    "WUiOiAiUlNBIFRlc3RlciIsICJpYXQiOiAxNzAwMDAwMDAwLCAiZXhwIjogNDEwMjQ0NDgwMH0.jGP-SPAQfXEGTWii3Zhw3"
    "7b5mBtTTO8qcX9oejhCa0aIEFVsU4Jx1KXeMyqUnClsN64GaeQnAEaaTiJ3lDVY_9kjDwVlkCEtEHrbrKfWgyOOqBml_bL7V"
    "8_iLGB2fxrLO4shdyJ5_KSerRs_2GGbsMvb9oiW-JK9lUcSSnqAUJLcOcAAcfHekltmyGTzYCatfqyoSOBIAhiU1ZyRybi09"
    "UpCtL_jbpQflo22nq2XDdNK2aV-wsHLQTVJ61-1K2_ojatUODIQBeqDo-joAgjiKHSA4Ku54lF_Anojrw0zLVORUNDXPVObA"
    "FEV7Xs7As1xJ0lpV_jIPDMFAWaiQM5SmA";
const std::string kRsaUnknownKidToken =
    "eyJhbGciOiAiUlMyNTYiLCAidHlwIjogIkpXVCIsICJraWQiOiAia2lkLXVua25vd24ifQ.eyJzdWIiOiAicnNhLXN1YiIsI"
    "CJhdWQiOiAidGVzdC1jbGllbnQiLCAiZW1haWwiOiAicnNhQGV4YW1wbGUuY29tIiwgImVtYWlsX3ZlcmlmaWVkIjogdHJ1Z"
    "SwgIm5hbWUiOiAiUlNBIFRlc3RlciIsICJpYXQiOiAxNzAwMDAwMDAwLCAiZXhwIjogNDEwMjQ0NDgwMH0.Of7Be-U_OnzhL"
    "KneYP6r17Rsc_O0qJ7wWp2zzjaZV5OcY3ToVJm6ilgSCpy78_6Fh_UO4z-cjtGHzV8008FcuQR-z4n8Sa-8ch0aJ4CS9FhAj"
    "N9apUu_bryasOkEtWz7KLDkCWrjYjnx7R9qy-xY61OSD_TMtziIvTqzkV4ULHurJQcbL3GBUOfYcSkDixCr3QFmLQa1JFQRP"
    "igoQSiE_ZEh6GRxQPyGXHZBL-qiH7kd4PpLYWK_RXLpoQLrLUwdaBzlQqkSQ-OV0sf3_ha7dt2FvpHC4jBH7-GUGJVMWhgwg"
    "Kl0OGb1lhnukNR58SW62sq7VSgVyJcXTnIHPw6XvQ";

/// Minimal OIDC provider on loopback: discovery document and token endpoint.
class FakeProvider {
public:
    FakeProvider() {
        listen_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listen_ == kInvalidSocket)
            throw std::runtime_error("socket failed");
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        socklen_t len = sizeof(addr);
        if (::bind(listen_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
            ::listen(listen_, 16) != 0 ||
            ::getsockname(listen_, reinterpret_cast<sockaddr *>(&addr), &len) != 0) {
            closeSocket(listen_);
            throw std::runtime_error("bind failed");
        }
        origin_ = "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port));
        thread_ = std::thread([this] { run(); });
    }

    ~FakeProvider() {
        stop_ = true;
        thread_.join();
        closeSocket(listen_);
    }

    [[nodiscard]] const std::string &origin() const { return origin_; }

    void setTokenResponse(const json &response, int status = 200) {
        std::lock_guard lock(mu_);
        token_ = response;
        token_status_ = status;
    }

    std::map<std::string, std::string> lastExchange() {
        std::lock_guard lock(mu_);
        return exchange_;
    }

private:
    void run() {
        while (!stop_) {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(listen_, &fds);
            timeval tv{};
            tv.tv_usec = 50000;
            if (::select(static_cast<int>(listen_) + 1, &fds, nullptr, nullptr, &tv) <= 0)
                continue;
            const Socket client = ::accept(listen_, nullptr, nullptr);
            if (client == kInvalidSocket)
                continue;
            serve(client);
            closeSocket(client);
        }
    }

    void serve(Socket client) {
        std::string raw;
        char buf[4096];
        std::size_t head_end = std::string::npos, length = 0;
        while (true) {
            if (head_end == std::string::npos && (head_end = raw.find("\r\n\r\n")) != std::string::npos) {
                std::string head = raw.substr(0, head_end);
                std::ranges::transform(head, head.begin(),
                                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (const auto at = head.find("content-length:"); at != std::string::npos)
                    length = std::stoul(head.substr(at + 15));
            }
            if (head_end != std::string::npos && raw.size() >= head_end + 4 + length)
                break;
            const auto n = ::recv(client, buf, sizeof(buf), 0);
            if (n <= 0)
                return;
            raw.append(buf, static_cast<std::size_t>(n));
        }

        const auto sp1 = raw.find(' ');
        const auto path = raw.substr(sp1 + 1, raw.find(' ', sp1 + 1) - sp1 - 1);
        int status = 404;
        json reply = {{"error", "not_found"}};
        if (path == "/.well-known/openid-configuration") {
            status = 200;
            reply = {
                {"issuer", origin_},
                {"authorization_endpoint", origin_ + "/authorize"},
                {"token_endpoint", origin_ + "/oauth/token"},
                {"jwks_uri", origin_ + "/keys"}
            };
        } else if (path == "/keys") {
            status = 200;
            reply = {{"keys", json::array({{{"kty", "RSA"}, {"kid", "kid-1"}, {"n", kRsaModulus}, {"e", "AQAB"}}})}};
        } else if (path == "/oauth/token" && raw.starts_with("POST ")) {
            std::lock_guard lock(mu_);
            exchange_ = parseQuery(raw.substr(head_end + 4, length));
            status = token_status_;
            reply = token_;
        }

        const auto body = reply.dump();
        const auto out = "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Error") +
                         "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                         std::to_string(body.size()) + "\r\n\r\n" + body;
        std::size_t sent = 0;
        while (sent < out.size()) {
            const auto n = ::send(client, out.data() + sent, static_cast<int>(out.size() - sent), 0);
            if (n <= 0)
                break;
            sent += static_cast<std::size_t>(n);
        }
    }

    Socket listen_ = kInvalidSocket;
    std::string origin_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
    std::mutex mu_;
    json token_ = json::object();
    int token_status_ = 200;
    std::map<std::string, std::string> exchange_;
};

TestHttp::Headers bearer(const std::string &token) { return {{"Authorization", "Bearer " + token}}; }

json claimsFor(const std::string &sub, const std::string &email) {
    const auto now = static_cast<long long>(std::time(nullptr));
    return {{"sub", sub}, {"aud", kClientId}, {"email", email}, {"email_verified", true},
            {"name", "OAuth Tester"}, {"iat", now}, {"exp", now + 300}};
}

} // namespace

class IntegrationOAuthTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        TestHelpers::setEnvVar("MB_OAUTH_ENCRYPTION_KEY", "0123456789abcdef0123456789abcdef");
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());
        provider = std::make_unique<FakeProvider>();

        ASSERT_EQ(post("/api/v1/schemas", {{"name", kEntity}, {"type", "auth"}, {"auth", {{"oauth", true}}}}), 201)
                << body;
        ASSERT_EQ(post("/api/v1/sys/oauth/providers", {
                      {"name", kProvider},
                      {"client_id", kClientId},
                      {"client_secret", kClientSecret},
                      {"discovery_url", provider->origin() + "/.well-known/openid-configuration"}
                  }), 201) << body;
        providerId = data()["id"].get<std::string>();
        ASSERT_EQ(post("/api/v1/sys/oauth/entity-config", config()), 200) << body;
        grant(claimsFor("sub-1", "oauth1@example.com"));
    }

    void TearDown() override {
        try {
            const auto sql = mantis().db().session();
            *sql << "DELETE FROM mb_oauth_accounts WHERE provider_id = :id", soci::use(providerId);
            *sql << "DELETE FROM mb_oauth_states WHERE provider_id = :id", soci::use(providerId);
        } catch (const std::exception &) {
        }
        if (!providerId.empty())
            client->Delete("/api/v1/sys/oauth/providers/" + providerId, bearer(adminToken));
        TestHelpers::cleanupTestEntity(*client, kEntity, adminToken);
        provider.reset();
        TestHelpers::setEnvVar("MB_OAUTH_ENCRYPTION_KEY");
        MbServerFixture::TearDown();
    }

    [[nodiscard]] json config() const { return {{"entity_name", kEntity}, {"provider_id", providerId}}; }

    int record(const std::unique_ptr<TestHttp::Response> &res) {
        body = res->body;
        location = res->header("Location");
        return res->status;
    }

    json data() const { return json::parse(body)["data"]; }

    int get(const std::string &path, const TestHttp::Headers &headers = {}) {
        return record(client->Get(path, headers));
    }

    int post(const std::string &path, const json &payload) {
        return record(client->Post(path, bearer(adminToken), payload.dump(), "application/json"));
    }

    static std::string route(const std::string &tail) { return "/api/v1/auth/" + kEntity + "/oauth/" + tail; }

    void grant(const json &claims, const std::string &secret = kClientSecret) {
        provider->setTokenResponse({{"access_token", "fake-access"}, {"token_type", "Bearer"},
                                    {"id_token", signHs256(claims, secret)}});
    }

    std::map<std::string, std::string> authorize() {
        EXPECT_EQ(get(route("authorize/" + kProvider)), 302) << body;
        const auto q = location.find('?');
        EXPECT_EQ(location.substr(0, q), provider->origin() + "/authorize");
        return q == std::string::npos ? std::map<std::string, std::string>{} : parseQuery(location.substr(q + 1));
    }

    int callback(const std::string &state, const std::string &name = kProvider) {
        return get(route("callback/" + name) + "?code=fake-code&state=" + state);
    }

    std::unique_ptr<TestHttp::Client> client;
    std::unique_ptr<FakeProvider> provider;
    std::string adminToken, providerId, body, location;
};

TEST_F(IntegrationOAuthTest, CallbackCreatesUserAndSignsInAgain) {
    auto params = authorize();
    EXPECT_EQ(params["client_id"], kClientId);
    EXPECT_EQ(params["response_type"], "code");
    EXPECT_EQ(params["code_challenge_method"], "S256");
    ASSERT_FALSE(params["state"].empty());

    ASSERT_EQ(callback(params["state"]), 200) << body;
    const auto first = data();
    EXPECT_EQ(first["is_new_user"], true);
    EXPECT_EQ(first["user"]["email"], "oauth1@example.com");
    EXPECT_FALSE(first["user"].contains("password"));

    auto exchange = provider->lastExchange();
    EXPECT_EQ(exchange["grant_type"], "authorization_code");
    EXPECT_EQ(exchange["code"], "fake-code");
    EXPECT_EQ(exchange["client_secret"], kClientSecret);
    EXPECT_EQ(exchange["redirect_uri"], params["redirect_uri"]);
    EXPECT_EQ(mb::generatePKCEChallenge(exchange["code_verifier"]), params["code_challenge"]);

    // State is single use.
    EXPECT_EQ(callback(params["state"]), 400) << body;

    ASSERT_EQ(callback(authorize()["state"]), 200) << body;
    const auto second = data();
    EXPECT_EQ(second["is_new_user"], false);
    EXPECT_EQ(second["user"]["id"], first["user"]["id"]);

    const auto user = bearer(second["token"].get<std::string>());
    ASSERT_EQ(get(route("accounts"), user), 200) << body;
    ASSERT_EQ(data().size(), 1u);
    EXPECT_EQ(data()[0]["provider"], kProvider);
    EXPECT_EQ(data()[0]["provider_user_id"], "sub-1");

    EXPECT_EQ(record(client->Delete(route("link/" + kProvider), user)), 200) << body;
    EXPECT_EQ(record(client->Delete(route("link/" + kProvider), user)), 404) << body;
    ASSERT_EQ(get(route("accounts"), user), 200) << body;
    EXPECT_TRUE(data().empty());
}

TEST_F(IntegrationOAuthTest, CallbackReusesExistingAccountWithSameEmail) {
    ASSERT_EQ(post("/api/v1/entities/" + kEntity, {{"name", "Existing"}, {"email", "oauth1@example.com"},
                                                   {"password", TestConfig::getTestPassword()}}), 201) << body;
    const auto existing = data()["id"];

    ASSERT_EQ(callback(authorize()["state"]), 200) << body;
    EXPECT_EQ(data()["is_new_user"], false);
    EXPECT_EQ(data()["user"]["id"], existing);
}

TEST_F(IntegrationOAuthTest, CallbackRejectsBadStateAndBadTokens) {
    EXPECT_EQ(get(route("callback/" + kProvider)), 400) << body;
    EXPECT_EQ(callback("unknown-state"), 400) << body;
    EXPECT_EQ(callback(authorize()["state"], "google"), 400) << body;
    EXPECT_TRUE(provider->lastExchange().empty());

    grant(claimsFor("sub-1", "oauth1@example.com"), "a-different-signing-secret-entirely");
    EXPECT_EQ(callback(authorize()["state"]), 400) << body;

    auto expired = claimsFor("sub-1", "oauth1@example.com");
    expired["iat"] = 1000;
    expired["exp"] = 2000;
    grant(expired);
    EXPECT_EQ(callback(authorize()["state"]), 400) << body;

    provider->setTokenResponse({{"error", "invalid_grant"}}, 400);
    EXPECT_EQ(callback(authorize()["state"]), 400) << body;

    provider->setTokenResponse({{"access_token", "fake-access"}});
    EXPECT_EQ(callback(authorize()["state"]), 400) << body;

    EXPECT_TRUE(mantis().entity(kEntity).list().empty());
}

TEST_F(IntegrationOAuthTest, ProviderMustBeEnabledForEntity) {
    ASSERT_EQ(get(route("providers")), 200) << body;
    bool listed = false;
    for (const auto &p: data())
        listed = listed || (p["name"] == kProvider && p["enabled_for_entity"] == true);
    EXPECT_TRUE(listed) << body;

    EXPECT_EQ(record(client->Delete("/api/v1/sys/oauth/entity-config", bearer(adminToken), config().dump(),
                                    "application/json")), 200) << body;
    EXPECT_EQ(get(route("authorize/" + kProvider)), 400) << body;

    EXPECT_EQ(get("/api/v1/sys/oauth/providers"), 401) << body;
    EXPECT_EQ(record(client->Delete("/api/v1/sys/oauth/providers/" + providerId, bearer(adminToken))), 200) << body;
    EXPECT_EQ(record(client->Delete("/api/v1/sys/oauth/providers/" + providerId, bearer(adminToken))), 404) << body;
}

TEST_F(IntegrationOAuthTest, CallbackVerifiesRs256WithProviderJwks) {
    provider->setTokenResponse({{"access_token", "fake-access"}, {"id_token", kRsaUnknownKidToken}});
    EXPECT_EQ(callback(authorize()["state"]), 400) << body;

    auto tampered = kRsaToken;
    auto &c = tampered[tampered.size() - 20];
    c = c == 'A' ? 'B' : 'A';
    provider->setTokenResponse({{"access_token", "fake-access"}, {"id_token", tampered}});
    EXPECT_EQ(callback(authorize()["state"]), 400) << body;

    provider->setTokenResponse({{"access_token", "fake-access"}, {"id_token", kRsaToken}});
    ASSERT_EQ(callback(authorize()["state"]), 200) << body;
    EXPECT_EQ(data()["user"]["email"], "rsa@example.com");
}

TEST_F(IntegrationOAuthTest, LinkAttachesIdentityToSignedInUser) {
    const auto password = TestConfig::getTestPassword();
    const auto signUp = [&](const std::string &email) {
        EXPECT_EQ(post("/api/v1/entities/" + kEntity,
                       {{"name", "Linker"}, {"email", email}, {"password", password}}), 201) << body;
        return data()["id"].get<std::string>();
    };
    const auto link = [&](const TestHttp::Headers &headers) {
        const json payload = {{"code", "fake-code"}, {"state", authorize()["state"]}};
        return record(client->Post(route("link/" + kProvider), headers, payload.dump(), "application/json"));
    };
    const auto alice = signUp("alice@example.com");
    signUp("bob@example.com");
    const auto aliceAuth = bearer(TestHelpers::loginUser(*client, kEntity, "alice@example.com", password));
    const auto bobAuth = bearer(TestHelpers::loginUser(*client, kEntity, "bob@example.com", password));

    EXPECT_EQ(link({}), 401) << body;
    EXPECT_EQ(link(bearer(adminToken)), 403) << body;

    // The provider email differs, yet the identity lands on Alice.
    ASSERT_EQ(link(aliceAuth), 200) << body;
    EXPECT_EQ(data()["user"]["id"], alice);
    EXPECT_EQ(data()["is_new_user"], false);
    EXPECT_EQ(data()["user"]["email_verified"], false);
    EXPECT_EQ(mantis().entity(kEntity).list().size(), 2u);

    EXPECT_EQ(link(aliceAuth), 200) << body;
    EXPECT_EQ(link(bobAuth), 409) << body;

    ASSERT_EQ(callback(authorize()["state"]), 200) << body;
    EXPECT_EQ(data()["user"]["id"], alice);
}
