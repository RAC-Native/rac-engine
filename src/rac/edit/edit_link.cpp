// See edit_link.h.
#include "edit_link.h"

#include <algorithm>

#if defined(_WIN32)
// (not yet: Link::open says so)
#else
#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <random>
#include <sys/socket.h>
#include <unistd.h>
#if defined(__WIIU__) && !defined(MSG_NOSIGNAL)
#define MSG_NOSIGNAL 0  // (wut's sockets raise no SIGPIPE: nothing to turn off)
#endif
#endif

namespace rac::edit {

int Clock::steps(int wanted, std::uint64_t frame) const {
    if (wanted <= 0) return 0;
    if (paused_) return pending_ > 0 ? 1 : 0;
    if (until_ != 0) {
        if (frame >= until_) return 0;
        return static_cast<int>(std::min<std::uint64_t>(static_cast<std::uint64_t>(wanted), until_ - frame));
    }
    return wanted;
}

bool Clock::ran(int ran, std::uint64_t frame) {
    if (ran <= 0) return false;
    if (paused_) {
        if (pending_ == 0) return false;
        pending_ -= std::min<std::uint64_t>(pending_, static_cast<std::uint64_t>(ran));
        return pending_ == 0;
    }
    if (until_ != 0 && frame >= until_) {
        paused_ = true;
        until_ = 0;
        return true;
    }
    return false;
}

Link::~Link() { close(); }

#if defined(_WIN32)

bool Link::open(std::uint16_t, std::string& why) {
    why = "the edit link is not on Windows yet";
    return false;
}
void Link::poll(const std::function<std::string(int, const std::string&)>&) {}
void Link::broadcast(const std::string&) {}
bool Link::send(int, const std::string&) { return false; }
bool Link::write_all(int, const std::string&) { return false; }
int Link::clients() const { return 0; }
void Link::drop(Client&) {}
void Link::sweep() {}
void Link::close() {}

#else

namespace {
constexpr size_t kLineMax = 1u << 20;  // (a line longer than this: not the editor)
constexpr size_t kClientsMax = 16;
constexpr int kStuckMs = 2000;  // (a client that takes nothing for so long is let go: the game waits for it meanwhile)

std::string new_token() {
    std::random_device rd;  // (the system's own random numbers)
    std::string s;
    for (int i = 0; i < 4; ++i) {
        char part[9];
        std::snprintf(part, sizeof part, "%08x", static_cast<unsigned>(rd()));
        s += part;
    }
    return s;
}
}  // namespace

bool Link::open(std::uint16_t port, std::string& why) {
    close();
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        why = std::string("socket: ") + std::strerror(errno);
        return false;
    }
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // (127.0.0.1 only: never another address)
    if (::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(fd, 4) != 0) {
        why = std::string("127.0.0.1:") + std::to_string(port) + ": " + std::strerror(errno);
        ::close(fd);
        return false;
    }
    socklen_t n = sizeof a;
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &n);
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    listener_ = fd;
    port_ = ntohs(a.sin_port);
    token_ = new_token();
    std::printf("[edit] token %s\n", token_.c_str());  // (the editor's: it reads the game's log)
    std::fflush(stdout);
    return true;
}

bool Link::write_all(int fd, const std::string& s) {
    size_t at = 0;
    while (at < s.size()) {
        const ssize_t k = ::send(fd, s.data() + at, s.size() - at, MSG_NOSIGNAL);
        if (k > 0) {
            at += static_cast<size_t>(k);
            continue;
        }
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {  // (a full send buffer: the editor is reading, or never will)
            pollfd p{fd, POLLOUT, 0};
            if (::poll(&p, 1, kStuckMs) > 0) continue;
        }
        return false;
    }
    return true;
}

// clients_ keeps its places while poll goes through it, whatever on_line calls (broadcast, send, close): a client gone is only
// marked (fd -1), and swept when nobody is going through them
void Link::drop(Client& c) {
    if (c.fd >= 0) ::close(c.fd);
    c.fd = -1;
}

void Link::sweep() {
    if (polling_) return;
    clients_.erase(std::remove_if(clients_.begin(), clients_.end(), [](const Client& c) { return c.fd < 0; }), clients_.end());
}

int Link::clients() const {
    return static_cast<int>(std::count_if(clients_.begin(), clients_.end(), [](const Client& c) { return c.fd >= 0 && c.known; }));
}

void Link::poll(const std::function<std::string(int, const std::string&)>& on_line) {
    if (listener_ < 0 || polling_) return;
    struct Going {  // (on_line may throw)
        Link& l;
        explicit Going(Link& link) : l(link) { l.polling_ = true; }
        ~Going() {
            l.polling_ = false;
            l.sweep();
        }
    } going(*this);
    for (;;) {
        const int c = ::accept(listener_, nullptr, nullptr);
        if (c < 0) break;
        if (clients_.size() >= kClientsMax) {
            ::close(c);
            continue;
        }
        ::fcntl(c, F_SETFL, ::fcntl(c, F_GETFL) | O_NONBLOCK);
        const int one = 1;
        ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        clients_.push_back(Client{c, next_id_++, false, {}});
    }
    char buf[4096];
    for (size_t i = 0; i < clients_.size(); ++i) {
        std::string in = std::move(clients_[i].in);
        while (clients_[i].fd >= 0 && in.size() <= kLineMax) {
            const ssize_t k = ::recv(clients_[i].fd, buf, sizeof buf, 0);
            if (k > 0) {
                in.append(buf, static_cast<size_t>(k));
                continue;
            }
            if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) drop(clients_[i]);
            break;
        }
        size_t at = 0, nl;
        while (clients_[i].fd >= 0 && (nl = in.find('\n', at)) != std::string::npos) {
            std::string line = in.substr(at, nl - at);
            at = nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!clients_[i].known) {  // (its first line is the token, or it is let go unheard: a web page's request, another program)
                if (line == token_) clients_[i].known = true;
                else drop(clients_[i]);
                continue;
            }
            if (line.empty()) continue;
            const std::string answer = on_line(clients_[i].id, line);
            if (clients_[i].fd >= 0 && !answer.empty() && !write_all(clients_[i].fd, answer + "\n")) drop(clients_[i]);
        }
        in.erase(0, at);
        if (in.size() > (clients_[i].known ? kLineMax : token_.size() + 1)) drop(clients_[i]);
        clients_[i].in = std::move(in);
    }
}

void Link::broadcast(const std::string& line) {
    for (Client& c : clients_)
        if (c.fd >= 0 && c.known && !write_all(c.fd, line + "\n")) drop(c);
    sweep();
}

bool Link::send(int client, const std::string& line) {
    bool sent = false;
    for (Client& c : clients_)
        if (c.fd >= 0 && c.known && c.id == client && !(sent = write_all(c.fd, line + "\n"))) drop(c);
    sweep();
    return sent;
}

void Link::close() {
    for (Client& c : clients_) drop(c);
    sweep();
    if (listener_ >= 0) ::close(listener_);
    listener_ = -1;
    port_ = 0;
    token_.clear();
}

#endif

}  // namespace rac::edit
