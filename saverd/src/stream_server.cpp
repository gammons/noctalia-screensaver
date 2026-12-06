#include "stream_server.hpp"

#include "protocol.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

constexpr uint32_t kMaxSide = 4096;
constexpr uint64_t kMaxPixels = 4194304;

bool setNonBlockCloexec(int fd) {
  int fl = ::fcntl(fd, F_GETFL);
  if (fl < 0 || ::fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) return false;
  int fdfl = ::fcntl(fd, F_GETFD);
  return fdfl >= 0 && ::fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC) == 0;
}

} // namespace

std::unique_ptr<StreamServer> StreamServer::listen(const std::string& path, std::string& err) {
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (path.empty() || path.size() >= sizeof addr.sun_path) {
    err = "invalid socket path length: " + path;
    return nullptr;
  }
  std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);

  int fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    err = std::string("socket: ") + std::strerror(errno);
    return nullptr;
  }
  if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0) {
    err = "bind " + path + ": " + std::strerror(errno);
    ::close(fd);
    return nullptr;
  }
  // From here on the path is ours; the destructor unlinks it.
  std::unique_ptr<StreamServer> server(new StreamServer);
  server->listenFd_ = fd;
  server->path_ = path;
  if (::chmod(path.c_str(), 0600) < 0) {
    err = "chmod " + path + ": " + std::strerror(errno);
    return nullptr;
  }
  if (::listen(fd, 8) < 0) {
    err = "listen " + path + ": " + std::strerror(errno);
    return nullptr;
  }
  return server;
}

StreamServer::~StreamServer() {
  onClientCountChanged = nullptr;
  while (!clients_.empty()) dropClient(clients_.begin()->first);
  if (listenFd_ >= 0) ::close(listenFd_);
  if (!path_.empty()) ::unlink(path_.c_str());
}

void StreamServer::addClient(int fd) {
  if (!setNonBlockCloexec(fd)) {
    ::close(fd);
    return;
  }
  Client c;
  c.fd = fd;
  clients_.emplace(fd, std::move(c));
  if (onClientCountChanged) onClientCountChanged(clients_.size());
}

std::vector<int> StreamServer::pollFds() const {
  std::vector<int> fds;
  if (listenFd_ >= 0) fds.push_back(listenFd_);
  for (const auto& [fd, c] : clients_) fds.push_back(fd);
  return fds;
}

size_t StreamServer::clientCount() const { return clients_.size(); }

bool StreamServer::wantsFrame() const {
  for (const auto& [fd, c] : clients_)
    if (c.outstanding) return true;
  return false;
}

void StreamServer::onReadable(int fd) {
  if (fd == listenFd_) {
    acceptClients();
  } else if (clients_.count(fd)) {
    readMessage(fd);
  }
}

void StreamServer::acceptClients() {
  for (;;) {
    int fd = ::accept4(listenFd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) {
      if (errno == EINTR) continue;
      return; // EAGAIN, or a transient accept error: try again on the next poll
    }
    addClient(fd);
  }
}

void StreamServer::readMessage(int fd) {
  Client& c = clients_.at(fd);
  uint8_t buf[32];
  ssize_t n = ::recv(fd, buf, sizeof buf, MSG_DONTWAIT | MSG_TRUNC);
  if (n < 0) {
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
    dropClient(fd);
    return;
  }
  if (n == 0 || n > ssize_t(sizeof buf)) {
    dropClient(fd);
    return;
  }
  auto msg = proto::decode({buf, size_t(n)});
  if (!msg) {
    dropClient(fd);
    return;
  }

  if (msg->type == proto::ClientMsg::Hello) {
    if (c.gotHello || msg->arg != 1) {
      dropClient(fd);
      return;
    }
    c.gotHello = true;
    return;
  }

  // REQUEST
  if (!c.gotHello || c.outstanding) {
    dropClient(fd);
    return;
  }
  ++requests_;
  c.inflight = -1;
  if (seq_ > c.lastSentSeq && seq_ > staleSeq_) {
    if (!serve(c)) dropClient(fd);
  } else {
    c.outstanding = true;
  }
}

void StreamServer::publish(const uint8_t* rgba, uint32_t w, uint32_t h) {
  if (!rgba || w == 0 || h == 0 || w > kMaxSide || h > kMaxSide || uint64_t(w) * h > kMaxPixels)
    return;
  frame_.assign(rgba, rgba + size_t(w) * h * 4);
  frameW_ = w;
  frameH_ = h;
  ++seq_;

  std::vector<int> failed;
  for (auto& [fd, c] : clients_)
    if (c.outstanding && !serve(c)) failed.push_back(fd);
  for (int fd : failed) dropClient(fd);
}

bool StreamServer::serve(Client& c) {
  int id = c.lastSlot == 0 ? 1 : 0;
  if (id == c.inflight) id ^= 1;
  Slot& s = c.slots[id];

  if (!s.attached || s.w != frameW_ || s.h != frameH_) {
    releaseSlot(s);
    const size_t bytes = frame_.size();
    int mfd = ::memfd_create("noctalia-saverd", MFD_ALLOW_SEALING | MFD_CLOEXEC);
    if (mfd < 0) return false;
    void* map = MAP_FAILED;
    if (::ftruncate(mfd, off_t(bytes)) == 0 && ::fcntl(mfd, F_ADD_SEALS, F_SEAL_SHRINK) == 0)
      map = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
    if (map == MAP_FAILED) {
      ::close(mfd);
      return false;
    }
    s.fd = mfd;
    s.map = map;
    s.bytes = bytes;
    s.w = frameW_;
    s.h = frameH_;
    auto msg = proto::encodeBuffer(uint32_t(id), s.w, s.h);
    if (!sendAll(c, msg.data(), msg.size(), mfd)) return false;
    s.attached = true;
  }

  std::memcpy(s.map, frame_.data(), s.bytes);
  auto msg = proto::encodeFrame(uint32_t(id));
  if (!sendAll(c, msg.data(), msg.size())) return false;
  c.inflight = id;
  c.lastSlot = id;
  c.lastSentSeq = seq_;
  c.outstanding = false;
  return true;
}

bool StreamServer::sendAll(Client& c, const void* data, size_t len, int attachFd) {
  iovec iov{const_cast<void*>(data), len};
  msghdr msg{};
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int))];
  if (attachFd >= 0) {
    std::memset(ctl, 0, sizeof ctl);
    msg.msg_control = ctl;
    msg.msg_controllen = sizeof ctl;
    cmsghdr* cm = CMSG_FIRSTHDR(&msg);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(cm), &attachFd, sizeof(int));
  }
  for (;;) {
    ssize_t n = ::sendmsg(c.fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
    if (n == ssize_t(len)) return true;
    if (n < 0 && errno == EINTR) continue;
    return false; // EPIPE, ECONNRESET, or a client that stopped draining its socket
  }
}

void StreamServer::releaseSlot(Slot& s) {
  if (s.map) ::munmap(s.map, s.bytes);
  if (s.fd >= 0) ::close(s.fd);
  s = Slot{};
}

void StreamServer::dropClient(int fd) {
  auto it = clients_.find(fd);
  if (it == clients_.end()) return;
  for (Slot& s : it->second.slots) releaseSlot(s);
  ::close(fd);
  clients_.erase(it);
  if (onClientCountChanged) onClientCountChanged(clients_.size());
}
