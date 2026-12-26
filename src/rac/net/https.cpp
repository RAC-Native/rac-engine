// rac::net's HTTPS client (https.h): a worker thread over WinHTTP or libcurl.
#include "https.h"
#if defined(__ANDROID__)
#include <jni.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <wincrypt.h>
#include <winhttp.h>
#elif (defined(__linux__) && !defined(__ANDROID__)) || defined(__APPLE__)
#define RAC_NET_CURL 1
#include <dlfcn.h>
#elif defined(__WIIU__) && defined(RAC_NET_WIIU_CURL)
// rac1's Wii U (RAC_NET_WIIU_CURL, the game links it): libcurl linked into the game (devkitPro's wiiu-curl over wiiu-mbedtls: the console's own TLS has neither
// ECDSA keys nor today's roots), the certificates from a file next to the game (RAC_NET_CA_FILE, default cacert.pem)
#define RAC_NET_CURL 1
#define RAC_NET_CURL_LINKED 1
#include <cstdlib>
extern "C" {
int curl_global_init(long);
void* curl_easy_init();
int curl_easy_setopt(void*, int, ...);
int curl_easy_perform(void*);
int curl_easy_getinfo(void*, int, ...);
void curl_easy_cleanup(void*);
const char* curl_easy_strerror(int);
struct curl_slist* curl_slist_append(struct curl_slist*, const char*);
void curl_slist_free_all(struct curl_slist*);
}
#endif

namespace rac::net {

#ifdef __ANDROID__
// Installed by the NativeActivity bootstrap before it starts the game.
// No Activity is retained. The VM, class and method live for the game process.
static JavaVM* vm = nullptr;
static jclass client = nullptr;
static jmethodID request = nullptr;
extern "C" __attribute__((visibility("default"))) void rac_android_https(JNIEnv* env, jclass cls) {
    if (client || env->GetJavaVM(&vm) != JNI_OK) return;
    request = env->GetStaticMethodID(cls, "request", "([B[B[B[BII)[B");
    if (request) client = static_cast<jclass>(env->NewGlobalRef(cls));
    if (env->ExceptionCheck()) env->ExceptionClear();
}
#endif

#if defined(_WIN32) || defined(RAC_NET_CURL) || defined(__ANDROID__)

namespace {
constexpr size_t kMaxAnswer = 4u << 20;  // the directory's longest list is well below
constexpr int kConnectMs = 5'000, kTotalMs = 10'000;
constexpr size_t kPinLength = 43;  // 32 bytes in base64url without padding

// one blocking request at a time; stop() ends it early, from another thread, and every later one at once
class Backend {
public:
    virtual ~Backend() = default;
    virtual void run(const HttpRequest& request, HttpResponse& out) = 0;
    virtual void stop() = 0;
};

bool acceptable(const HttpRequest& r, std::string& error) {
    if (r.url.rfind("https://", 0) != 0) error = "not an https address";
    else if (!r.pin.empty() && r.pin.size() != kPinLength) error = "not a key fingerprint";
    else if (r.bearer.find_first_of("\r\n") != std::string::npos) error = "not a token";
    return error.empty();
}

#ifdef RAC_NET_CURL

// libcurl's C interface, by its documented numbers (curl/curl.h; they never change), so that its headers are not needed
struct Curl {
    using Handle = void*;
    struct List;
    enum : int { kOk = 0, kPinMismatch = 90 };
    enum Option : int {
        kTimeoutMs = 155, kConnectTimeoutMs = 156, kNoSignal = 99, kNoProgress = 43, kFollowLocation = 52,
        kSslVerifyPeer = 64, kSslVerifyHost = 81, kSslVersion = 32, kProtocols = 181,
        kWriteData = 10001, kUrl = 10002, kErrorBuffer = 10010, kPostFields = 10015, kUserAgent = 10018,
        kHttpHeader = 10023, kCustomRequest = 10036, kXferInfoData = 10057, kPinnedPublicKey = 10230,
        kPostFieldSize = 60, kWriteFunction = 20011, kXferInfoFunction = 20219, kCaInfo = 10065,
    };
    static constexpr int kInfoResponseCode = 0x200000 + 2;
    static constexpr long kGlobalDefault = 3, kTls12 = 6, kOnlyHttps = 2;

    int (*global_init)(long) = nullptr;
    Handle (*init)() = nullptr;
    int (*setopt)(Handle, int, ...) = nullptr;
    int (*perform)(Handle) = nullptr;
    int (*getinfo)(Handle, int, ...) = nullptr;
    void (*cleanup)(Handle) = nullptr;
    const char* (*strerror)(int) = nullptr;
    List* (*append)(List*, const char*) = nullptr;
    void (*free_all)(List*) = nullptr;
    bool ready = false;

    static const Curl& get() {  // opened once and kept: libcurl cannot be unloaded safely
        static const Curl curl;
        return curl;
    }

private:
#ifdef RAC_NET_CURL_LINKED
    Curl() {
        global_init = &curl_global_init;
        init = &curl_easy_init;
        setopt = &curl_easy_setopt;
        perform = &curl_easy_perform;
        getinfo = &curl_easy_getinfo;
        cleanup = &curl_easy_cleanup;
        strerror = &curl_easy_strerror;
        append = reinterpret_cast<List* (*)(List*, const char*)>(&curl_slist_append);
        free_all = reinterpret_cast<void (*)(List*)>(&curl_slist_free_all);
        ready = global_init(kGlobalDefault) == kOk;
    }
#else
    Curl() {
        void* lib = nullptr;
#ifdef __APPLE__
        for (const char* name : {"/usr/lib/libcurl.4.dylib"})
#else
        for (const char* name : {"libcurl.so.4", "libcurl-gnutls.so.4"})
#endif
            if (!lib) lib = dlopen(name, RTLD_NOW | RTLD_LOCAL);
        if (!lib) return;
        auto find = [&](auto& f, const char* name) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(dlsym(lib, name));
            return f != nullptr;
        };
        ready = find(global_init, "curl_global_init") && find(init, "curl_easy_init") && find(setopt, "curl_easy_setopt") &&
                find(perform, "curl_easy_perform") && find(getinfo, "curl_easy_getinfo") &&
                find(cleanup, "curl_easy_cleanup") && find(strerror, "curl_easy_strerror") &&
                find(append, "curl_slist_append") && find(free_all, "curl_slist_free_all") &&
                global_init(kGlobalDefault) == kOk;
    }
#endif
};

class CurlBackend final : public Backend {
public:
    void run(const HttpRequest& r, HttpResponse& out) override {
        const Curl& c = Curl::get();
        // a handle per request: the connection is not kept, a heartbeat every 15 s would mostly find it closed
        const std::unique_ptr<void, void (*)(void*)> h(c.init(), c.cleanup);
        std::unique_ptr<Curl::List, void (*)(Curl::List*)> headers(nullptr, c.free_all);
        if (!h) {
            out.error = "libcurl did not start";
            return;
        }
        char detail[256] = {};  // CURL_ERROR_SIZE
        bool ok = true;
        auto set = [&](Curl::Option o, auto v) { ok = ok && c.setopt(h.get(), o, v) == Curl::kOk; };
        auto header = [&](const std::string& line) {
            Curl::List* more = c.append(headers.get(), line.c_str());
            ok = ok && more;
            if (more) {
                (void)headers.release();
                headers.reset(more);
            }
        };
        set(Curl::kErrorBuffer, static_cast<char*>(detail));
        set(Curl::kUrl, r.url.c_str());
        set(Curl::kProtocols, Curl::kOnlyHttps);
        set(Curl::kSslVersion, Curl::kTls12);  // or later
        set(Curl::kFollowLocation, 0L);
        set(Curl::kNoSignal, 1L);
        set(Curl::kConnectTimeoutMs, static_cast<long>(kConnectMs));
        set(Curl::kTimeoutMs, static_cast<long>(kTotalMs));
        set(Curl::kUserAgent, "rac-engine");
#ifdef RAC_NET_CURL_LINKED
        static const char* const ca = std::getenv("RAC_NET_CA_FILE") != nullptr ? std::getenv("RAC_NET_CA_FILE") : "cacert.pem";
        if (r.pin.empty()) set(Curl::kCaInfo, ca);
#endif
        set(Curl::kSslVerifyPeer, r.pin.empty() ? 1L : 0L);
        set(Curl::kSslVerifyHost, r.pin.empty() ? 2L : 0L);
        std::string pin;
        if (!r.pin.empty()) {
            pin = "sha256//" + r.pin + "=";
            for (size_t i = 8; i < pin.size(); ++i) pin[i] = pin[i] == '-' ? '+' : pin[i] == '_' ? '/' : pin[i];
            set(Curl::kPinnedPublicKey, pin.c_str());  // a libcurl that cannot check it fails here, and nothing is sent
        }
        set(Curl::kCustomRequest, r.method.c_str());
        if (!r.body.empty()) {
            set(Curl::kPostFieldSize, static_cast<long>(r.body.size()));
            set(Curl::kPostFields, r.body.c_str());
        }
        header("Content-Type: application/json");
        if (!r.bearer.empty()) header("Authorization: Bearer " + r.bearer);
        set(Curl::kHttpHeader, headers.get());
        set(Curl::kWriteFunction, &CurlBackend::on_data);
        set(Curl::kWriteData, static_cast<void*>(&out.body));
        set(Curl::kNoProgress, 0L);
        set(Curl::kXferInfoFunction, &CurlBackend::on_progress);
        set(Curl::kXferInfoData, static_cast<void*>(&stopped_));
        if (!ok) {
            out.error = "libcurl is too old";
            return;
        }
        const int result = c.perform(h.get());
        long status = 0;
        if (result == Curl::kOk && c.getinfo(h.get(), Curl::kInfoResponseCode, &status) == Curl::kOk) {
            out.status = static_cast<int>(status);
            return;
        }
        out.body.clear();
        out.error = result == Curl::kPinMismatch ? "the server's key is not the one in the address"
                    : detail[0]                  ? detail
                                                 : c.strerror(result);
    }

    void stop() override { stopped_ = true; }  // curl asks on_progress several times a second

private:
    static size_t on_data(char* data, size_t size, size_t count, void* to) {
        auto& body = *static_cast<std::string*>(to);
        const size_t n = size * count;
        if (n > kMaxAnswer - body.size()) return 0;  // ends the request
        body.append(data, n);
        return n;
    }
    static int on_progress(void* stop, int64_t, int64_t, int64_t, int64_t) {
        return static_cast<const std::atomic<bool>*>(stop)->load() ? 1 : 0;
    }

    std::atomic<bool> stopped_{false};
};

std::unique_ptr<Backend> open_backend(std::string* error) {
    if (Curl::get().ready) return std::make_unique<CurlBackend>();
    if (error) *error = "libcurl is not installed";  // (linked: it did not start)
    return nullptr;
}

#elif defined(__ANDROID__)

class AndroidBackend final : public Backend {
public:
    void run(const HttpRequest& r, HttpResponse& out) override {
        if (stopped_) return;
        // Never send a pinned request over a connection without pin verification.
        if (!r.pin.empty()) {
            out.error = "pinned directories are not supported on Android";
            return;
        }
        JNIEnv* env = nullptr;
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            out.error = "cannot attach the HTTPS worker";
            return;
        }
        // Byte arrays preserve UTF-8 (JNI's NewStringUTF uses modified UTF-8).
        auto bytes = [env](const std::string& s) {
            if (env->ExceptionCheck()) return static_cast<jbyteArray>(nullptr);
            auto b = env->NewByteArray(static_cast<jsize>(s.size()));
            if (b && !s.empty()) env->SetByteArrayRegion(b, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
            return b;
        };
        auto method = bytes(r.method), url = bytes(r.url), token = bytes(r.bearer), body = bytes(r.body);
        jbyteArray result = nullptr;
        if (!env->ExceptionCheck())
            result = static_cast<jbyteArray>(env->CallStaticObjectMethod(client, request, method, url, token, body, kConnectMs, kTotalMs));
        if (env->ExceptionCheck()) env->ExceptionClear();
        const jsize n = result ? env->GetArrayLength(result) : 0;
        if (n >= 2 && static_cast<size_t>(n) <= kMaxAnswer + 2) {
            jbyte status[2];
            env->GetByteArrayRegion(result, 0, 2, status);
            out.status = (status[0] & 255) * 256 + (status[1] & 255);
            out.body.resize(n - 2);
            if (n > 2) env->GetByteArrayRegion(result, 2, n - 2, reinterpret_cast<jbyte*>(out.body.data()));
        } else out.error = "Android HTTPS request failed";
        vm->DetachCurrentThread();
    }
    void stop() override { stopped_ = true; }

private:
    std::atomic<bool> stopped_{false};
};

std::unique_ptr<Backend> open_backend(std::string* error) {
    if (client) return std::make_unique<AndroidBackend>();
    if (error) *error = "Android HTTPS has not been installed";
    return nullptr;
}

#else  // WinHTTP

struct CloseInternet {
    void operator()(HINTERNET h) const { WinHttpCloseHandle(h); }
};
using Internet = std::unique_ptr<void, CloseInternet>;

std::wstring wide(const std::string& s) {
    std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
    return w;
}

std::string base64url(const BYTE* data, size_t size) {
    static constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string s;
    uint32_t v = 0;
    int bits = 0;
    for (size_t i = 0; i < size; ++i) {
        v = (v << 8) | data[i];
        for (bits += 8; bits >= 6; bits -= 6) s += kDigits[(v >> (bits - 6)) & 63];
    }
    if (bits) s += kDigits[(v << (6 - bits)) & 63];
    return s;
}

class WinHttpBackend final : public Backend {
public:
    explicit WinHttpBackend(Internet session) : session_(std::move(session)) {}

    void run(const HttpRequest& r, HttpResponse& out) override {
        auto failed = [&](const char* what) {
            const DWORD e = GetLastError();
            out.status = 0;
            out.body.clear();
            out.error = std::string(what) + " (" + std::to_string(e) + ")";
        };
        const std::wstring url = wide(r.url);
        wchar_t host[256] = {}, path[2048] = {};
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof parts;
        parts.lpszHostName = host;
        parts.dwHostNameLength = 256;
        parts.lpszUrlPath = path;
        parts.dwUrlPathLength = 2048;
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) return failed("not an https address");
        const Internet connection(WinHttpConnect(session_.get(), host, parts.nPort, 0));
        if (!connection) return failed("cannot connect");
        const HINTERNET request = WinHttpOpenRequest(connection.get(), wide(r.method).c_str(), path, nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request) return failed("cannot open the request");
        {
            const std::lock_guard lock(mutex_);
            active_ = request;
        }
        const std::unique_ptr<WinHttpBackend, void (*)(WinHttpBackend*)> closing(this, [](WinHttpBackend* b) { b->close_active(); });
        if (stopped_) return failed("stopped");
        DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never)) return failed("cannot set the request");
        Pin pin{*this, r.pin};
        if (!r.pin.empty()) {
            DWORD ignore = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                           SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
            DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&pin);
            // the key is checked in the callback: after the TLS handshake and before the request (its token) is sent
            if (!WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &ignore, sizeof ignore) ||
                !WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof context) ||
                WinHttpSetStatusCallback(request, &WinHttpBackend::on_status, WINHTTP_CALLBACK_FLAG_SEND_REQUEST, 0) ==
                    WINHTTP_INVALID_STATUS_CALLBACK)
                return failed("cannot set the request");
        }
        std::wstring headers = L"Content-Type: application/json\r\n";
        if (!r.bearer.empty()) headers += L"Authorization: Bearer " + wide(r.bearer) + L"\r\n";
        const auto size = static_cast<DWORD>(r.body.size());
        const bool sent = WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(headers.size()),
                                             size ? const_cast<char*>(r.body.data()) : WINHTTP_NO_REQUEST_DATA, size, size,
                                             reinterpret_cast<DWORD_PTR>(&pin));
        if (!r.pin.empty() && !pin.matched) {
            failed("no answer");
            if (pin.seen) out.error = "the server's key is not the one in the address";
            return;
        }
        if (!sent || !WinHttpReceiveResponse(request, nullptr)) return failed("no answer");
        DWORD status = 0, length = sizeof status;
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                 &status, &length, WINHTTP_NO_HEADER_INDEX))
            return failed("no status");
        for (char chunk[8192];;) {
            DWORD got = 0;
            if (!WinHttpReadData(request, chunk, sizeof chunk, &got) || got > kMaxAnswer - out.body.size())
                return failed("the answer was cut");
            if (!got) break;
            out.body.append(chunk, got);
        }
        out.status = static_cast<int>(status);
    }

    void stop() override {
        stopped_ = true;
        close_active();
    }

private:
    // closing the request is how WinHTTP ends a blocked call; whoever comes first closes it, once
    void close_active() {
        const std::lock_guard lock(mutex_);
        if (active_) WinHttpCloseHandle(std::exchange(active_, nullptr));
    }
    struct Pin {
        WinHttpBackend& backend;
        const std::string& wanted;
        bool matched = false, seen = false;
    };
    static void CALLBACK on_status(HINTERNET request, DWORD_PTR context, DWORD status, LPVOID, DWORD) {
        if (status != WINHTTP_CALLBACK_STATUS_SENDING_REQUEST || !context) return;
        Pin& pin = *reinterpret_cast<Pin*>(context);
        PCCERT_CONTEXT cert = nullptr;
        DWORD size = sizeof cert;
        pin.matched = false;
        if (WinHttpQueryOption(request, WINHTTP_OPTION_SERVER_CERT_CONTEXT, &cert, &size) && cert) {
            pin.seen = true;
            pin.matched = key_fingerprint(cert) == pin.wanted;
            CertFreeCertificateContext(cert);
        }
        if (!pin.matched) pin.backend.close_active();  // ends WinHttpSendRequest with nothing sent
    }
    static std::string key_fingerprint(PCCERT_CONTEXT cert) {
        BYTE key[4096], hash[32];  // the key's SubjectPublicKeyInfo (DER), its SHA-256
        DWORD key_size = sizeof key, hash_size = sizeof hash;
        if (!CryptEncodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, &cert->pCertInfo->SubjectPublicKeyInfo, 0, nullptr, key, &key_size) ||
            !CryptHashCertificate2(L"SHA256", 0, nullptr, key, key_size, hash, &hash_size))
            return {};
        return base64url(hash, hash_size);
    }

    Internet session_;
    std::mutex mutex_;
    HINTERNET active_ = nullptr;
    std::atomic<bool> stopped_{false};
};

std::unique_ptr<Backend> open_backend(std::string* error) {
    Internet session(WinHttpOpen(L"rac-engine", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    DWORD tls12 = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;  // a Windows 10 that does not know 1.3 refuses the pair
    if (session && WinHttpSetTimeouts(session.get(), kConnectMs, kConnectMs, kTotalMs, kTotalMs) &&
        (WinHttpSetOption(session.get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls) ||
         WinHttpSetOption(session.get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &tls12, sizeof tls12)))
        return std::make_unique<WinHttpBackend>(std::move(session));
    if (error) *error = "WinHTTP did not start (" + std::to_string(GetLastError()) + ")";
    return nullptr;
}

#endif

// The thread and the game's side share State, so the game's side can leave a thread the system does not let go of at once.
class Worker final : public HttpClient {
public:
    explicit Worker(std::unique_ptr<Backend> backend)
        : state_(std::make_shared<State>(std::move(backend))), thread_([state = state_] { state->work(); }) {}

    ~Worker() override {
        std::unique_lock lock(state_->mutex);
        state_->closing = true;
        state_->changed.notify_all();
        auto finished = [this] { return state_->finished; };
        if (!state_->changed.wait_for(lock, std::chrono::seconds(1), finished)) {
            state_->requests.clear();
            lock.unlock();
            state_->backend->stop();
            lock.lock();
            state_->changed.wait_for(lock, std::chrono::milliseconds(1'500), finished);
        }
        const bool done = state_->finished;
        lock.unlock();
        if (done) thread_.join();
        else thread_.detach();  // it ends with its request's timeout
    }

    uint64_t send(HttpRequest request) override {
        const std::lock_guard lock(state_->mutex);
        state_->requests.push_back({++last_id_, std::move(request)});
        state_->changed.notify_all();
        return last_id_;
    }

    bool poll(HttpResponse& out) override {
        const std::lock_guard lock(state_->mutex);
        if (state_->answers.empty()) return false;
        out = std::move(state_->answers.front());
        state_->answers.pop_front();
        return true;
    }

private:
    struct Waiting {
        uint64_t id;
        HttpRequest request;
    };
    struct State {
        explicit State(std::unique_ptr<Backend> b) : backend(std::move(b)) {}

        void work() {
            std::unique_lock lock(mutex);
            for (;;) {
                changed.wait(lock, [this] { return closing || !requests.empty(); });
                if (requests.empty()) break;
                const Waiting next = std::move(requests.front());
                requests.pop_front();
                lock.unlock();
                HttpResponse answer;
                answer.id = next.id;
                if (acceptable(next.request, answer.error)) backend->run(next.request, answer);
                lock.lock();
                answers.push_back(std::move(answer));
            }
            finished = true;
            changed.notify_all();
        }

        const std::unique_ptr<Backend> backend;
        std::mutex mutex;  // everything below
        std::condition_variable changed;
        std::deque<Waiting> requests;
        std::deque<HttpResponse> answers;
        bool closing = false, finished = false;
    };

    uint64_t last_id_ = 0;
    std::shared_ptr<State> state_;
    std::thread thread_;
};
}  // namespace

std::unique_ptr<HttpClient> open_https(std::string* error) {
    auto backend = open_backend(error);
    return backend ? std::make_unique<Worker>(std::move(backend)) : nullptr;
}

#else

std::unique_ptr<HttpClient> open_https(std::string* error) {
    if (error) *error = "this platform has no HTTPS of its own";
    return nullptr;
}

#endif

}  // namespace rac::net
