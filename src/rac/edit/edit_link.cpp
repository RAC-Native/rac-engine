// See edit_link.h.
#include "edit_link.h"

#include <algorithm>

#if defined(_WIN32)
// (not yet: Link::open says so)
#else
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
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
void Link::close() {}

#else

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
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            ::usleep(200);  // (a full send buffer: the editor reads; lines are short)
            continue;
        }
        return false;
    }
    return true;
}

void Link::poll(const std::function<std::string(int, const std::string&)>& on_line) {
    if (listener_ < 0) return;
    polling_ = true;
    for (;;) {
        const int c = ::accept(listener_, nullptr, nullptr);
        if (c < 0) break;
        ::fcntl(c, F_SETFL, ::fcntl(c, F_GETFL) | O_NONBLOCK);
        const int one = 1;
        ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        clients_.push_back(Client{c, next_id_++, {}});
    }
    char buf[4096];
    for (size_t i = 0; i < clients_.size();) {
        Client& cl = clients_[i];
        bool gone = false;
        for (;;) {
            const ssize_t k = ::recv(cl.fd, buf, sizeof buf, 0);
            if (k > 0) {
                cl.in.append(buf, static_cast<size_t>(k));
                continue;
            }
            if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) gone = true;
            break;
        }
        size_t nl;
        while (!gone && (nl = cl.in.find('\n')) != std::string::npos) {
            std::string line = cl.in.substr(0, nl);
            cl.in.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            const int id = cl.id, fd = cl.fd;
            const std::string answer = on_line(id, line);  // (may broadcast: clients_ is not changed by it, polling_)
            if (!answer.empty() && !write_all(fd, answer + "\n")) gone = true;
        }
        if (gone) {
            ::close(clients_[i].fd);
            clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    polling_ = false;
}

void Link::broadcast(const std::string& line) {
    for (size_t i = 0; i < clients_.size();) {
        if (write_all(clients_[i].fd, line + "\n") || polling_) {  // (from poll's on_line: a client gone is let go by poll's next read)
            ++i;
        } else {
            ::close(clients_[i].fd);
            clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

bool Link::send(int client, const std::string& line) {
    for (const Client& c : clients_)
        if (c.id == client) return write_all(c.fd, line + "\n");
    return false;
}

void Link::close() {
    for (const Client& c : clients_) ::close(c.fd);
    clients_.clear();
    if (listener_ >= 0) ::close(listener_);
    listener_ = -1;
    port_ = 0;
}

#endif

}  // namespace rac::edit
