#pragma once
// rac/net/https.h - HTTPS requests for the network directory (directory.h), with the system's own library and certificate
// store: WinHTTP on Windows, libcurl on Linux and macOS, opened when first used, so a game neither links nor ships one
// and still runs where there is none. The requests run one after another on a thread of their own: send() and poll() never
// wait. rac1's Wii U links libcurl (RAC_NET_WIIU_CURL); another platform with neither gives its own HttpClient.
#include <cstdint>
#include <memory>
#include <string>

namespace rac::net {

struct HttpRequest {
    std::string method;  // GET, POST, PATCH, DELETE
    std::string url;     // https:// only: anything else is refused
    std::string pin;     // not empty: the certificate's key must have this SHA-256 (base64url, 43 characters), and who
                         // signed the certificate, its name and its dates do not count
    std::string bearer;  // not empty: the Authorization header's token
    std::string body;    // JSON, or empty
};

struct HttpResponse {
    uint64_t id = 0;    // send()'s
    int status = 0;     // 0: no answer (error says why)
    std::string body;
    std::string error;
};

class HttpClient {
public:
    virtual ~HttpClient() = default;
    virtual uint64_t send(HttpRequest request) = 0;  // its id, never 0
    virtual bool poll(HttpResponse& out) = 0;        // in the order sent
};

// The system's. nullptr where it has none (error says what is missing). Its destructor gives the requests still waiting
// up to a second (a game unlisted on the way out), then stops them.
std::unique_ptr<HttpClient> open_https(std::string* error = nullptr);

}  // namespace rac::net
