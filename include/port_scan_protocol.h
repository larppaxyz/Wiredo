#pragma once

#include <stddef.h>
#include <stdint.h>

namespace portScan {

enum class Service : uint8_t { Open, Http, Ftp, Telnet, Smb, Tls, Ssh, Smtp, Vnc, Rtsp };
enum class Probe : uint8_t { Banner, Http, Ftp, Telnet, Smb, LegacySmb, Netbios, Tls, Rtsp };

constexpr uint32_t MAX_PORT = 65535;
constexpr size_t BUFFER_SIZE = 512;
constexpr size_t MAX_PROBES = 7;

class PortOrder {
public:
  void reset(bool full);
  uint16_t next() const;
  void advance();
  uint32_t total() const;

private:
  size_t common = 0;
  uint32_t remaining = 1;
  bool fullScan = false;
};

const char *portHint(uint16_t port);
const char *serviceName(Service service);
bool passiveOnly(uint16_t port);
size_t probesFor(uint16_t port, Probe (&probes)[MAX_PROBES]);
bool ftpGreetingComplete(const uint8_t *data, size_t size);
bool netbiosAccepted(const uint8_t *data, size_t size);
Service identify(Probe probe, const uint8_t *data, size_t size);
size_t request(Probe probe, uint32_t ip, uint16_t port, const uint8_t (&random)[32],
               uint8_t (&buffer)[BUFFER_SIZE]);

} // namespace portScan
