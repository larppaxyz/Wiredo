#pragma once

#include "port_scan_protocol.h"

#include <memory>

namespace portScan {

constexpr uint8_t ROWS = 5;

struct Target {
  uint32_t ip = 0, epoch = 0;
  uint8_t bssid[6] = {};
};

enum class Phase : uint8_t { Idle, Running, Complete, Stopped, LinkLost, Unavailable, ResourceError };
enum class Mode : uint8_t { Quick, Full, Inventory };

struct Match {
  uint16_t port = 0;
  Service service = Service::Open;
};

struct Page {
  uint32_t index = 0;
  uint8_t count = 0;
  Match rows[ROWS];
};

struct Status {
  uint32_t id = 0, tested = 0, total = 0, open = 0;
  Phase phase = Phase::Idle;
  bool detailLimit = false;
  Page page;
};

struct Finding {
  uint32_t ip = 0;
  Match match;
};

struct Inventory {
  uint32_t id = 0, currentIp = 0, open = 0;
  uint16_t finished = 0, total = 0;
  Phase phase = Phase::Idle;
  uint8_t count = 0;
  Finding recent[ROWS];
};

using ResultSink = void (*)(const Target &, uint16_t, Service);

bool onSession(const Target &target, uint32_t epoch, const uint8_t *bssid);

class Scanner {
public:
  ~Scanner();
  void start(uint32_t id, const Target &target, uint32_t localIp, bool full, uint32_t now,
             ResultSink resultSink = nullptr);
  void stop(uint32_t id, Phase phase);
  void clear(uint32_t id);
  void tick(uint32_t now, uint32_t epoch, const uint8_t *bssid);
  void showPage(uint32_t index);
  const Status &status() const { return state; }
  const Target &target() const { return peer; }

private:
  enum class Step : uint8_t { Free, OpenSocket, Connecting, Reading, Writing };
  struct Connection {
    int fd = -1;
    uint16_t port = 0;
    Step step = Step::Free;
    Probe probe = Probe::Banner;
    Probe probes[MAX_PROBES];
    uint8_t nextProbe = 0, probeCount = 0;
    bool open = false;
    uint32_t deadline = 0;
    size_t size = 0, sent = 0;
    uint8_t data[BUFFER_SIZE];
  };
  struct ConnectionPool { Connection slots[6]; };

  void close(Connection &connection);
  bool connect(Connection &connection, uint32_t now);
  void connected(Connection &connection, uint32_t now);
  void writeProbe(Connection &connection, uint32_t now);
  void nextProbe(Connection &connection, uint32_t now, bool reuseSocket = false);
  void poll(Connection &connection, uint32_t now);
  void finish(Connection &connection, Service service = Service::Open);
  bool recordOpen(uint16_t port);

  Status state;
  Target peer;
  PortOrder order;
  uint32_t own = 0, nextConnectAt = 0, localErrorAt = 0;
  bool waitingForSocket = false;
  std::unique_ptr<ConnectionPool> connections;
  // Eight 1 KiB bitmap blocks are allocated only as result ranges are used.
  static constexpr size_t BITMAP_BLOCK_SIZE = 1024;
  std::unique_ptr<uint8_t[]> openPorts[8];
  static constexpr size_t DETAIL_LIMIT = 256;
  std::unique_ptr<Match[]> details;
  size_t detailCount = 0;
  ResultSink report = nullptr;
};

} // namespace portScan
