#include <catch2/catch_test_macros.hpp>

#include "stream_server.hpp"

#include <cerrno>
#include <fcntl.h>
#include <cstring>
#include <filesystem>
#include <optional>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

struct Received {
  std::vector<uint32_t> words;
  int fd = -1;
};

// Returns nullopt on EAGAIN/EOF/error (errnoOut tells which; 0 means EOF).
std::optional<Received> recvWithFd(int sock, int* errnoOut = nullptr) {
  uint8_t buf[64];
  alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int))];
  iovec iov{buf, sizeof buf};
  msghdr msg{};
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = ctl;
  msg.msg_controllen = sizeof ctl;
  ssize_t n = ::recvmsg(sock, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
  if (n <= 0) {
    if (errnoOut) *errnoOut = n == 0 ? 0 : errno;
    return std::nullopt;
  }
  Received r;
  for (ssize_t i = 0; i + 4 <= n; i += 4) {
    uint32_t v;
    std::memcpy(&v, buf + i, 4);
    r.words.push_back(v);
  }
  for (cmsghdr* c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c))
    if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
      std::memcpy(&r.fd, CMSG_DATA(c), sizeof(int));
  return r;
}

struct Mapped {
  void* p = MAP_FAILED;
  size_t len = 0;
  Mapped(int fd, size_t n) : p(::mmap(nullptr, n, PROT_READ, MAP_SHARED, fd, 0)), len(n) {}
  ~Mapped() {
    if (p != MAP_FAILED) ::munmap(p, len);
  }
  std::vector<uint8_t> bytes() const {
    auto* b = static_cast<const uint8_t*>(p);
    return {b, b + len};
  }
};

struct Peer {
  StreamServer& server;
  int serverFd = -1;
  int fd = -1;
  std::vector<int> buffers = {-1, -1, -1, -1}; // fds received per buffer id

  explicit Peer(StreamServer& s) : server(s) {
    int sv[2];
    REQUIRE(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) == 0);
    serverFd = sv[0];
    fd = sv[1];
    server.addClient(serverFd);
  }
  ~Peer() {
    for (int b : buffers)
      if (b >= 0) ::close(b);
    if (fd >= 0) ::close(fd);
  }
  void send(std::initializer_list<uint32_t> ws) {
    std::vector<uint32_t> v(ws);
    REQUIRE(::send(fd, v.data(), v.size() * 4, MSG_NOSIGNAL) == ssize_t(v.size() * 4));
  }
  void sendBytes(size_t n) {
    std::vector<uint8_t> v(n, 0);
    REQUIRE(::send(fd, v.data(), n, MSG_NOSIGNAL) == ssize_t(n));
  }
  void hello() {
    send({1, 1});
    server.onReadable(serverFd);
  }
  void request() {
    send({2, 0});
    server.onReadable(serverFd);
  }
  bool closedByServer() {
    int e = -1;
    auto r = recvWithFd(fd, &e);
    return !r && e == 0;
  }
  bool nothingPending() {
    int e = -1;
    auto r = recvWithFd(fd, &e);
    return !r && e == EAGAIN;
  }
  // Reads a FRAME, consuming a preceding BUFFER if one is present. Returns the frame id or -1.
  int readFrame(std::vector<uint32_t>* bufferMsg = nullptr) {
    auto m = recvWithFd(fd);
    if (!m) return -1;
    if (m->words.size() == 4) {
      REQUIRE(m->words[0] == 1);
      REQUIRE(m->fd >= 0);
      if (bufferMsg) *bufferMsg = m->words;
      if (buffers[m->words[1]] >= 0) ::close(buffers[m->words[1]]);
      buffers[m->words[1]] = m->fd;
      m = recvWithFd(fd);
      if (!m) return -1;
    }
    REQUIRE(m->words.size() == 2);
    REQUIRE(m->words[0] == 2);
    return int(m->words[1]);
  }
};

std::vector<uint8_t> pattern(uint32_t w, uint32_t h, uint8_t seed) {
  std::vector<uint8_t> v(size_t(w) * h * 4);
  for (size_t i = 0; i < v.size(); ++i) v[i] = uint8_t(seed + i * 7);
  return v;
}

std::unique_ptr<StreamServer> makeServer(const std::string& name) {
  std::filesystem::create_directories("/tmp/opencode");
  std::string path = "/tmp/opencode/saverd-test-" + name + ".sock";
  std::filesystem::remove(path);
  std::string err;
  auto server = StreamServer::listen(path, err);
  INFO(err);
  return server;
}

size_t openFdCount() {
  size_t n = 0;
  for ([[maybe_unused]] auto& e : std::filesystem::directory_iterator("/proc/self/fd")) ++n;
  return n;
}

} // namespace

TEST_CASE("handshake then frame") {
  auto server = makeServer("hs");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.hello();
  p.request();
  CHECK(server->wantsFrame());
  auto px = pattern(4, 2, 3);
  server->publish(px.data(), 4, 2);
  CHECK_FALSE(server->wantsFrame());

  auto m = recvWithFd(p.fd);
  REQUIRE(m);
  REQUIRE(m->words.size() == 4);
  CHECK(m->words[0] == 1);
  CHECK(m->words[2] == 4);
  CHECK(m->words[3] == 2);
  REQUIRE(m->fd >= 0);
  uint32_t id = m->words[1];
  p.buffers[id] = m->fd;
  Mapped map(m->fd, 32);
  REQUIRE(map.p != MAP_FAILED);
  CHECK(map.bytes() == px);
  struct stat st{};
  REQUIRE(::fstat(m->fd, &st) == 0);
  CHECK(st.st_size == 32);
  CHECK((::fcntl(m->fd, F_GET_SEALS) & F_SEAL_SHRINK) != 0);

  auto f = recvWithFd(p.fd);
  REQUIRE(f);
  CHECK(f->words == std::vector<uint32_t>{2, id});
}

TEST_CASE("requestCount counts accepted REQUESTs") {
  auto server = makeServer("reqcount");
  REQUIRE(server != nullptr);
  Peer p(*server);
  CHECK(server->requestCount() == 0);
  p.hello();
  CHECK(server->requestCount() == 0);
  p.request();
  CHECK(server->requestCount() == 1);
  auto px = pattern(4, 2, 3);
  server->publish(px.data(), 4, 2);
  p.request();
  CHECK(server->requestCount() == 2);
}

TEST_CASE("requestCount ignores a rejected REQUEST") {
  auto server = makeServer("reqcount-bad");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.request(); // before HELLO: the client is dropped
  CHECK(server->requestCount() == 0);
}

TEST_CASE("listen binds with 0600 and destructor unlinks") {
  std::filesystem::create_directories("/tmp/opencode");
  std::string path = "/tmp/opencode/saverd-test-listen.sock";
  std::filesystem::remove(path);
  std::string err;
  {
    auto server = StreamServer::listen(path, err);
    REQUIRE(server != nullptr);
    struct stat st{};
    REQUIRE(::stat(path.c_str(), &st) == 0);
    CHECK((st.st_mode & 0777) == 0600);
    CHECK(server->pollFds().size() == 1);

    int c = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::strncpy(a.sun_path, path.c_str(), sizeof a.sun_path - 1);
    REQUIRE(::connect(c, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
    server->onReadable(server->pollFds()[0]);
    CHECK(server->clientCount() == 1);
    CHECK(server->pollFds().size() == 2);
    ::close(c);
  }
  CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("listen fails with a message on a bad path") {
  std::string err;
  CHECK(StreamServer::listen("/nonexistent-dir/x.sock", err) == nullptr);
  CHECK_FALSE(err.empty());
}

TEST_CASE("frame already available is sent immediately on REQUEST") {
  auto server = makeServer("imm");
  REQUIRE(server != nullptr);
  auto px = pattern(4, 2, 9);
  server->publish(px.data(), 4, 2);
  Peer p(*server);
  p.hello();
  CHECK(p.nothingPending());
  p.request();
  std::vector<uint32_t> bm;
  int id = p.readFrame(&bm);
  REQUIRE(id >= 0);
  REQUIRE(bm.size() == 4);
  Mapped map(p.buffers[id], 32);
  CHECK(map.bytes() == px);
  CHECK_FALSE(server->wantsFrame());
}

TEST_CASE("does not overwrite inflight buffer") {
  auto server = makeServer("inf");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.hello();
  p.request();
  auto a = pattern(4, 2, 1);
  auto b = pattern(4, 2, 50);
  auto c = pattern(4, 2, 100);

  server->publish(a.data(), 4, 2);
  int id0 = p.readFrame();
  CHECK(id0 == 0);

  // Second frame published while buffer 0 is inflight: nothing may be written.
  server->publish(b.data(), 4, 2);
  CHECK(p.nothingPending());
  Mapped m0(p.buffers[0], 32);
  CHECK(m0.bytes() == a);

  p.request();
  int id1 = p.readFrame();
  CHECK(id1 == 1);
  CHECK(m0.bytes() == a);
  Mapped m1(p.buffers[1], 32);
  CHECK(m1.bytes() == b);

  p.request();
  server->publish(c.data(), 4, 2);
  CHECK(p.readFrame() == 0);
  CHECK(m1.bytes() == b);
  CHECK(m0.bytes() == c);
}

TEST_CASE("no REQUEST means no FRAME") {
  auto server = makeServer("nr");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.hello();
  auto px = pattern(4, 2, 1);
  server->publish(px.data(), 4, 2);
  server->publish(px.data(), 4, 2);
  CHECK(p.nothingPending());
  CHECK_FALSE(server->wantsFrame());
}

TEST_CASE("size change re-sends BUFFER") {
  auto server = makeServer("sz");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.hello();
  p.request();
  auto big = pattern(4, 2, 1);
  auto small = pattern(2, 2, 2);

  std::vector<uint32_t> bm;
  server->publish(big.data(), 4, 2);
  CHECK(p.readFrame(&bm) == 0);
  CHECK(bm.size() == 4);

  p.request();
  server->publish(big.data(), 4, 2);
  bm.clear();
  CHECK(p.readFrame(&bm) == 1);
  CHECK(bm.size() == 4);

  // Same size, slot already attached: no BUFFER message.
  p.request();
  bm.clear();
  server->publish(big.data(), 4, 2);
  CHECK(p.readFrame(&bm) == 0);
  CHECK(bm.empty());

  p.request();
  bm.clear();
  server->publish(small.data(), 2, 2);
  CHECK(p.readFrame(&bm) == 1);
  REQUIRE(bm.size() == 4);
  CHECK(bm[1] == 1);
  CHECK(bm[2] == 2);
  CHECK(bm[3] == 2);
  Mapped m(p.buffers[1], 16);
  CHECK(m.bytes() == small);
}

TEST_CASE("REQUEST before HELLO closes") {
  auto server = makeServer("rbh");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.request();
  CHECK(server->clientCount() == 0);
  CHECK(p.closedByServer());
}

TEST_CASE("bad version closes") {
  auto server = makeServer("bv");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.send({1, 2});
  server->onReadable(p.serverFd);
  CHECK(server->clientCount() == 0);
  CHECK(p.closedByServer());
}

TEST_CASE("garbage closes") {
  auto server = makeServer("g");
  REQUIRE(server != nullptr);
  SECTION("wrong length") {
    Peer p(*server);
    p.sendBytes(7);
    server->onReadable(p.serverFd);
    CHECK(server->clientCount() == 0);
    CHECK(p.closedByServer());
  }
  SECTION("unknown type") {
    Peer p(*server);
    p.send({9, 0});
    server->onReadable(p.serverFd);
    CHECK(server->clientCount() == 0);
    CHECK(p.closedByServer());
  }
  SECTION("duplicate HELLO") {
    Peer p(*server);
    p.hello();
    p.hello();
    CHECK(server->clientCount() == 0);
    CHECK(p.closedByServer());
  }
  SECTION("REQUEST while already outstanding") {
    Peer p(*server);
    p.hello();
    p.request();
    p.request();
    CHECK(server->clientCount() == 0);
    CHECK(p.closedByServer());
  }
}

TEST_CASE("slow client does not block fast client") {
  auto server = makeServer("slow");
  REQUIRE(server != nullptr);
  Peer a(*server), b(*server);
  a.hello();
  b.hello();
  a.request();
  b.request();
  int framesA = 0, framesB = 0;
  for (int i = 0; i < 10; ++i) {
    auto px = pattern(4, 2, uint8_t(i));
    server->publish(px.data(), 4, 2);
    if (a.readFrame() >= 0) ++framesA;
    if (b.readFrame() >= 0) ++framesB;
    a.request();
  }
  CHECK(framesA == 10);
  CHECK(framesB == 1);
  CHECK(server->clientCount() == 2);
}

TEST_CASE("peer closing mid-stream is dropped cleanly") {
  auto server = makeServer("epipe");
  REQUIRE(server != nullptr);
  Peer p(*server);
  p.hello();
  p.request();
  ::close(p.fd);
  p.fd = -1;
  auto px = pattern(4, 2, 1);
  server->publish(px.data(), 4, 2); // EPIPE must not raise SIGPIPE
  CHECK(server->clientCount() == 0);
}

TEST_CASE("reconnect churn leaks no fds") {
  auto server = makeServer("churn");
  REQUIRE(server != nullptr);
  auto px = pattern(64, 36, 5);
  server->publish(px.data(), 64, 36);
  size_t baseline = openFdCount();
  for (int i = 0; i < 200; ++i) {
    {
      Peer p(*server);
      p.hello();
      p.request();
      REQUIRE(p.readFrame() >= 0);
      ::close(p.fd);
      p.fd = -1;
      server->onReadable(p.serverFd);
      // Peer destructor closes the received memfds.
    }
    REQUIRE(server->clientCount() == 0);
  }
  CHECK(openFdCount() == baseline);
  CHECK(server->clientCount() == 0);
}

TEST_CASE("onClientCountChanged fires 1 then 0") {
  auto server = makeServer("cc");
  REQUIRE(server != nullptr);
  std::vector<size_t> seen;
  server->onClientCountChanged = [&](size_t n) { seen.push_back(n); };
  {
    Peer p(*server);
    p.hello();
    p.request();
    CHECK(seen == std::vector<size_t>{1});
    ::close(p.fd);
    p.fd = -1;
    server->onReadable(p.serverFd);
  }
  CHECK(seen == std::vector<size_t>{1, 0});
}

TEST_CASE("invalidateFrame makes a fresh REQUEST wait for the next publish") {
  auto server = makeServer("inval");
  REQUIRE(server != nullptr);
  auto stale = pattern(4, 2, 9);
  auto fresh = pattern(4, 2, 77);
  server->publish(stale.data(), 4, 2);
  server->invalidateFrame();

  Peer p(*server);
  p.hello();
  p.request();
  CHECK(p.nothingPending()); // the cached frame is not sent
  CHECK(server->wantsFrame());

  server->publish(fresh.data(), 4, 2);
  int id = p.readFrame();
  REQUIRE(id >= 0);
  Mapped map(p.buffers[id], 32);
  CHECK(map.bytes() == fresh);
  CHECK_FALSE(server->wantsFrame());
}

TEST_CASE("frames published after invalidateFrame are served immediately again") {
  auto server = makeServer("inval-after");
  REQUIRE(server != nullptr);
  auto a = pattern(4, 2, 1);
  auto b = pattern(4, 2, 2);
  server->publish(a.data(), 4, 2);
  server->invalidateFrame();
  server->publish(b.data(), 4, 2);

  Peer p(*server);
  p.hello();
  p.request();
  int id = p.readFrame();
  REQUIRE(id >= 0);
  Mapped map(p.buffers[id], 32);
  CHECK(map.bytes() == b);
}
