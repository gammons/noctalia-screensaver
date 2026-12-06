#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class StreamServer {
public:
  // Binds and listens on `path` (chmod 0600). Returns null and fills `err` on failure.
  static std::unique_ptr<StreamServer> listen(const std::string& path, std::string& err);
  ~StreamServer();
  StreamServer(const StreamServer&) = delete;
  StreamServer& operator=(const StreamServer&) = delete;

  void addClient(int fd); // takes ownership; used by accept and by tests
  std::vector<int> pollFds() const; // listen fd (if any) + client fds
  void onReadable(int fd); // accept or read one message; protocol errors close that client
  bool wantsFrame() const; // any client has an outstanding REQUEST
  void publish(const uint8_t* rgba, uint32_t w, uint32_t h);
  // The cached frame is stale: a REQUEST is no longer answered from it, only by a
  // later publish(). Applies to every client, including ones that connect afterwards.
  void invalidateFrame() { staleSeq_ = seq_; }
  size_t clientCount() const;
  uint64_t requestCount() const { return requests_; } // valid REQUESTs received so far

  std::function<void(size_t)> onClientCountChanged;

private:
  struct Slot {
    int fd = -1;
    void* map = nullptr;
    size_t bytes = 0;
    uint32_t w = 0, h = 0;
    bool attached = false;
  };
  struct Client {
    int fd = -1;
    bool gotHello = false;
    bool outstanding = false;
    int inflight = -1;
    int lastSlot = -1;
    uint64_t lastSentSeq = 0;
    Slot slots[2];
  };

  StreamServer() = default;
  void acceptClients();
  void readMessage(int fd);
  void dropClient(int fd);
  bool serve(Client& c); // false => client must be dropped
  bool sendAll(Client& c, const void* data, size_t len, int attachFd = -1);
  static void releaseSlot(Slot& s);

  int listenFd_ = -1;
  std::string path_;
  std::map<int, Client> clients_;
  std::vector<uint8_t> frame_;
  uint32_t frameW_ = 0, frameH_ = 0;
  uint64_t seq_ = 0;
  uint64_t staleSeq_ = 0; // frames up to this sequence number are never served from the cache
  uint64_t requests_ = 0;
};
