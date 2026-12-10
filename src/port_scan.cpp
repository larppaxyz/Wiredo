#include "port_scan.h"

#include <algorithm>
#include <errno.h>
#include <fcntl.h>
#include <new>
#include <string.h>

#ifdef ARDUINO
#include <esp_system.h>
#include <lwip/sockets.h>
#define PORT_SOCKET(function) lwip_##function
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
#include <random>
#define PORT_SOCKET(function) ::function
#endif

namespace portScan {
namespace {

constexpr uint32_t CONNECT_MS = 500;
constexpr uint32_t BANNER_MS = 250;
constexpr uint32_t PROBE_MS = 750;
constexpr uint32_t CONNECT_SPACING_MS = 20;
constexpr uint32_t RESOURCE_WAIT_MS = 5000;

bool due(uint32_t now, uint32_t deadline) { return int32_t(now - deadline) >= 0; }
bool wouldBlock(int error) { return error == EAGAIN || error == EWOULDBLOCK || error == EINTR; }
bool localExhaustion(int error) {
  return error == ENOMEM || error == ENOBUFS || error == EMFILE || error == ENFILE ||
    error == EADDRINUSE || error == EADDRNOTAVAIL;
}

sockaddr_in endpoint(uint32_t ip, uint16_t port) {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(ip);
  address.sin_port = htons(port);
  return address;
}

void randomBytes(uint8_t (&bytes)[32]) {
#ifdef ARDUINO
  esp_fill_random(bytes, sizeof(bytes));
#else
  static std::random_device random;
  for (auto &byte : bytes) byte = uint8_t(random());
#endif
}

} // namespace

bool onSession(const Target &target, uint32_t epoch, const uint8_t *bssid) {
  return target.ip && epoch && target.epoch == epoch && bssid &&
    memcmp(target.bssid, bssid, sizeof(target.bssid)) == 0;
}

Scanner::~Scanner() { stop(state.id, Phase::Stopped); }

void Scanner::start(uint32_t id, const Target &target, uint32_t localIp, bool full, uint32_t now,
                    ResultSink resultSink) {
  clear(state.id);
  report = resultSink;
  state.id = id;
  peer = target;
  own = localIp;
  order.reset(full);
  state.total = order.total();
  nextConnectAt = now;
  waitingForSocket = false;
  connections.reset(new (std::nothrow) ConnectionPool);
  details.reset(new (std::nothrow) Match[DETAIL_LIMIT]);
  state.phase = connections && details ? Phase::Running : Phase::ResourceError;
  if (state.phase == Phase::ResourceError) {
    connections.reset();
    details.reset();
  }
}

void Scanner::close(Connection &connection) {
  if (connection.fd >= 0) PORT_SOCKET(close)(connection.fd);
  connection.fd = -1;
}

void Scanner::stop(uint32_t id, Phase phase) {
  if (id != state.id || state.phase != Phase::Running) return;
  for (auto &connection : connections->slots) {
    if (connection.open && report) report(peer, connection.port, Service::Open);
    close(connection);
  }
  connections.reset();
  state.phase = phase;
}

void Scanner::clear(uint32_t id) {
  if (state.id != id) return;
  stop(id, Phase::Stopped);
  for (auto &block : openPorts) block.reset();
  details.reset();
  detailCount = 0;
  state = {};
}

bool Scanner::recordOpen(uint16_t port) {
  const size_t byte = port / 8;
  auto &block = openPorts[byte / BITMAP_BLOCK_SIZE];
  if (!block) block.reset(new (std::nothrow) uint8_t[BITMAP_BLOCK_SIZE]());
  if (!block) return false;
  uint8_t &flags = block[byte % BITMAP_BLOCK_SIZE];
  const uint8_t flag = uint8_t(1u << (port % 8));
  if (!(flags & flag)) {
    flags |= flag;
    ++state.open;
  }
  return true;
}

void Scanner::finish(Connection &connection, Service service) {
  close(connection);
  connection.step = Step::Free;
  ++state.tested;
  if (connection.open && report) report(peer, connection.port, service);
  connection.open = false;
  if (service != Service::Open) {
    if (detailCount < DETAIL_LIMIT) {
      details[detailCount].port = connection.port;
      details[detailCount++].service = service;
    } else {
      state.detailLimit = true;
    }
  }
}

bool Scanner::connect(Connection &connection, uint32_t now) {
  nextConnectAt = now + CONNECT_SPACING_MS;
  connection.fd = PORT_SOCKET(socket)(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  int error = connection.fd < 0 ? errno : 0;
  const sockaddr_in source = endpoint(own, 0), destination = endpoint(peer.ip, connection.port);
  if (!error && (PORT_SOCKET(fcntl)(connection.fd, F_SETFL, O_NONBLOCK) < 0 ||
      PORT_SOCKET(bind)(connection.fd, reinterpret_cast<const sockaddr *>(&source), sizeof(source)) < 0))
    error = errno;
  if (error) {
    close(connection);
    if (!localExhaustion(error) || (waitingForSocket && due(now, localErrorAt + RESOURCE_WAIT_MS))) {
      stop(state.id, Phase::ResourceError);
    } else if (!waitingForSocket) {
      localErrorAt = now;
      waitingForSocket = true;
    }
    return false;
  }
  if (PORT_SOCKET(connect)(connection.fd, reinterpret_cast<const sockaddr *>(&destination), sizeof(destination)) == 0) {
    waitingForSocket = false;
    connected(connection, now);
    return true;
  }
  error = errno;
  if (localExhaustion(error)) {
    close(connection);
    if (waitingForSocket && due(now, localErrorAt + RESOURCE_WAIT_MS)) stop(state.id, Phase::ResourceError);
    else if (!waitingForSocket) { localErrorAt = now; waitingForSocket = true; }
    return false;
  }
  waitingForSocket = false;
  if (error == EINPROGRESS || error == EALREADY || wouldBlock(error)) {
    connection.step = Step::Connecting;
    connection.deadline = now + CONNECT_MS;
  } else {
    finish(connection);
  }
  return true;
}

void Scanner::connected(Connection &connection, uint32_t now) {
  connection.open = true;
  if (!recordOpen(connection.port)) {
    stop(state.id, Phase::ResourceError);
    return;
  }
  if (connection.probe == Probe::Banner) {
    connection.step = Step::Reading;
    connection.size = 0;
    connection.deadline = now + BANNER_MS;
  } else {
    writeProbe(connection, now);
  }
}

void Scanner::writeProbe(Connection &connection, uint32_t now) {
  uint8_t random[32]{};
  if (connection.probe == Probe::Tls || connection.probe == Probe::Smb) randomBytes(random);
  connection.size = request(connection.probe, peer.ip, connection.port, random, connection.data);
  connection.sent = 0;
  connection.step = Step::Writing;
  connection.deadline = now + PROBE_MS;
}

void Scanner::nextProbe(Connection &connection, uint32_t now, bool reuseSocket) {
  if (connection.nextProbe == connection.probeCount) {
    finish(connection);
    return;
  }
  connection.probe = connection.probes[connection.nextProbe++];
  if (reuseSocket) {
    writeProbe(connection, now);
  } else {
    close(connection);
    connection.step = Step::OpenSocket;
  }
}

void Scanner::poll(Connection &connection, uint32_t now) {
  if (connection.step == Step::Connecting) {
    if (due(now, connection.deadline)) { finish(connection); return; }
    fd_set writable, errors;
    FD_ZERO(&writable); FD_ZERO(&errors);
    FD_SET(connection.fd, &writable); FD_SET(connection.fd, &errors);
    timeval immediate{};
    int ready = PORT_SOCKET(select)(connection.fd + 1, nullptr, &writable, &errors, &immediate);
    if (ready == 0 || (ready < 0 && wouldBlock(errno))) return;
    int error = 0;
    socklen_t size = sizeof(error);
    if (ready < 0 || PORT_SOCKET(getsockopt)(connection.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0) {
      stop(state.id, Phase::ResourceError);
    } else if (localExhaustion(error)) {
      close(connection);
      connection.step = Step::OpenSocket;
      if (!waitingForSocket) { localErrorAt = now; waitingForSocket = true; }
    } else if (error) {
      finish(connection);
    } else {
      connected(connection, now);
    }
    return;
  }

  if (connection.step != Step::Writing && connection.step != Step::Reading) return;
  if (due(now, connection.deadline)) {
    nextProbe(connection, now, connection.probe == Probe::Banner && connection.size == 0);
    return;
  }
  if (connection.step == Step::Writing) {
#ifdef ARDUINO
    constexpr int sendFlags = MSG_DONTWAIT;
#else
    constexpr int sendFlags = MSG_DONTWAIT | MSG_NOSIGNAL;
#endif
    const int written = PORT_SOCKET(send)(connection.fd, connection.data + connection.sent,
      connection.size - connection.sent, sendFlags);
    if (written > 0) {
      connection.sent += written;
      if (connection.sent == connection.size) {
        connection.size = 0;
        connection.step = Step::Reading;
      }
    } else if (!written || !wouldBlock(errno)) {
      nextProbe(connection, now);
    }
    return;
  }

  const int count = PORT_SOCKET(recv)(connection.fd, connection.data + connection.size,
    sizeof(connection.data) - connection.size, MSG_DONTWAIT);
  if (count < 0 && wouldBlock(errno)) return;
  if (count <= 0) { nextProbe(connection, now); return; }
  connection.size += count;
  Service service = identify(connection.probe, connection.data, connection.size);
  if (service != Service::Open) {
    finish(connection, service);
  } else if (connection.probe == Probe::Netbios && netbiosAccepted(connection.data, connection.size)) {
    connection.probe = Probe::LegacySmb;
    writeProbe(connection, now);
  } else if (connection.probe == Probe::Banner && !passiveOnly(connection.port) &&
      ftpGreetingComplete(connection.data, connection.size)) {
    connection.probe = Probe::Ftp;
    writeProbe(connection, now);
  } else if (connection.size == sizeof(connection.data)) {
    nextProbe(connection, now);
  }
}

void Scanner::tick(uint32_t now, uint32_t epoch, const uint8_t *bssid) {
  if (state.phase != Phase::Running) return;
  if (!onSession(peer, epoch, bssid)) { stop(state.id, Phase::LinkLost); return; }
  for (auto &connection : connections->slots) {
    poll(connection, now);
    if (state.phase != Phase::Running) return;
  }
  if (state.tested == state.total) { stop(state.id, Phase::Complete); return; }
  if (!due(now, nextConnectAt)) return;
  for (auto &connection : connections->slots) {
    if (connection.step == Step::OpenSocket) { connect(connection, now); return; }
  }
  const uint16_t port = order.next();
  if (!port) return;
  for (auto &connection : connections->slots) {
    if (connection.step != Step::Free) continue;
    connection.port = port;
    connection.probe = Probe::Banner;
    connection.nextProbe = 0;
    connection.probeCount = probesFor(port, connection.probes);
    if (connect(connection, now)) order.advance();
    break;
  }
}

void Scanner::showPage(uint32_t index) {
  Page &page = state.page;
  page = {};
  page.index = std::min(index, state.open ? (state.open - 1) / ROWS : 0);
  uint32_t skip = page.index * ROWS;
  for (size_t block = 0; block < 8; ++block) {
    if (!openPorts[block]) continue;
    for (size_t byte = 0; byte < BITMAP_BLOCK_SIZE; ++byte) {
      const uint8_t bits = openPorts[block][byte];
      if (!bits) continue;
      for (uint8_t bit = 0; bit < 8; ++bit) {
        if (!(bits & (1u << bit))) continue;
        if (skip) { --skip; continue; }
        Match &entry = page.rows[page.count++];
        entry.port = uint16_t((block * BITMAP_BLOCK_SIZE + byte) * 8 + bit);
        for (size_t i = 0; i < detailCount; ++i) if (details[i].port == entry.port) {
          entry.service = details[i].service;
          break;
        }
        if (page.count == ROWS) return;
      }
    }
  }
}

} // namespace portScan
