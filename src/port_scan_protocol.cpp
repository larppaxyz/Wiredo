#include "port_scan_protocol.h"

#include <initializer_list>
#include <stdio.h>
#include <string.h>

namespace portScan {
namespace {

// IANA TCP assignments and common alternate ports used by local devices.
constexpr struct PortHint { uint16_t port; const char *name; Probe first; } hints[] = {
  {80, "HTTP", Probe::Http}, {443, "HTTPS", Probe::Tls}, {8080, "HTTP alt", Probe::Http},
  {8443, "HTTPS alt", Probe::Tls}, {21, "FTP", Probe::Banner}, {22, "SSH", Probe::Banner},
  {23, "Telnet", Probe::Telnet}, {445, "SMB", Probe::Smb}, {139, "NetBIOS", Probe::Netbios},
  {554, "RTSP", Probe::Rtsp}, {25, "SMTP", Probe::Banner}, {53, "DNS", Probe::Banner},
  {110, "POP3", Probe::Banner}, {135, "MS RPC", Probe::Banner}, {143, "IMAP", Probe::Banner},
  {465, "SMTPS", Probe::Tls}, {587, "Mail submission", Probe::Banner}, {631, "IPP", Probe::Http},
  {990, "FTPS", Probe::Tls}, {993, "IMAPS", Probe::Tls}, {995, "POP3S", Probe::Tls},
  {1883, "MQTT", Probe::Banner}, {2323, "Telnet alt", Probe::Telnet},
  {3306, "MySQL", Probe::Banner}, {3389, "RDP", Probe::Banner},
  {5000, "Web alt", Probe::Http}, {5001, "Web alt", Probe::Tls},
  {5432, "PostgreSQL", Probe::Banner}, {5900, "VNC", Probe::Banner},
  {8000, "Web alt", Probe::Http}, {8081, "Web alt", Probe::Http},
  {8554, "RTSP alt", Probe::Rtsp}, {8883, "MQTT over TLS", Probe::Tls},
  {9100, "Raw printing", Probe::Banner},
};
constexpr size_t COMMON_COUNT = sizeof(hints) / sizeof(hints[0]);

const PortHint *hintFor(uint16_t port) {
  for (const auto &hint : hints) if (hint.port == port) return &hint;
  return nullptr;
}

bool startsWith(const uint8_t *data, size_t size, const char *prefix) {
  size_t length = strlen(prefix);
  return size >= length && memcmp(data, prefix, length) == 0;
}

bool digit(uint8_t c) { return c >= '0' && c <= '9'; }
bool wordByte(uint8_t c) {
  return digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool hasWord(const uint8_t *data, size_t size, const char *word) {
  const size_t length = strlen(word);
  for (size_t i = 0; i + length <= size; ++i) {
    if ((i && wordByte(data[i - 1])) || (i + length < size && wordByte(data[i + length]))) continue;
    size_t j = 0;
    for (; j < length; ++j) {
      uint8_t byte = data[i + j];
      if (byte >= 'a' && byte <= 'z') byte -= 'a' - 'A';
      if (byte != uint8_t(word[j])) break;
    }
    if (j == length) return true;
  }
  return false;
}

size_t lineSize(const uint8_t *data, size_t size) {
  const auto *newline = static_cast<const uint8_t *>(memchr(data, '\n', size));
  return newline ? newline - data + 1 : 0;
}

bool statusLine(const uint8_t *data, size_t size, const char *version) {
  size_t length = lineSize(data, size);
  const size_t offset = strlen(version);
  return length >= offset + 5 && startsWith(data, length, version) &&
    data[offset] >= '1' && data[offset] <= '5' && digit(data[offset + 1]) &&
    digit(data[offset + 2]) && (data[offset + 3] == ' ' || data[offset + 3] == '\r') &&
    data[length - 2] == '\r';
}

bool telnetNegotiation(const uint8_t *data, size_t size) {
  for (size_t i = 0; i + 2 < size; ++i) {
    if ((data[i] >= 32 && data[i] <= 126) || data[i] == '\r' || data[i] == '\n' || data[i] == '\t') continue;
    if (data[i] != 255) return false;
    if (data[i + 1] == 255 || data[i + 1] == 241) { ++i; continue; }
    if (data[i + 1] >= 251 && data[i + 1] <= 254 && data[i + 2] != 255) return true;
    return false;
  }
  return false;
}

bool greetingCode(const uint8_t *data, size_t length, const char *code) {
  return length >= 5 && startsWith(data, length, code) && (data[3] == ' ' || data[3] == '-');
}

Service bannerService(const uint8_t *data, size_t size) {
  if (telnetNegotiation(data, size)) return Service::Telnet;
  for (size_t length; (length = lineSize(data, size)); data += length, size -= length) {
    if ((startsWith(data, length, "SSH-2.0-") || startsWith(data, length, "SSH-1.99-")) &&
        length > 9 && data[8] > ' ') return Service::Ssh;
    if (length == 12 && startsWith(data, length, "RFB ") && digit(data[4]) && digit(data[5]) &&
        digit(data[6]) && data[7] == '.' && digit(data[8]) && digit(data[9]) && digit(data[10]))
      return Service::Vnc;
    if (greetingCode(data, length, "220")) {
      if (hasWord(data + 4, length - 4, "SMTP") || hasWord(data + 4, length - 4, "ESMTP"))
        return Service::Smtp;
      if (hasWord(data + 4, length - 4, "FTP") || hasWord(data + 4, length - 4, "FTPD"))
        return Service::Ftp;
    }
  }
  return Service::Open;
}

uint16_t little16(const uint8_t *data) { return data[0] | uint16_t(data[1]) << 8; }
uint16_t big16(const uint8_t *data) { return uint16_t(data[0]) << 8 | data[1]; }
uint32_t big24(const uint8_t *data) { return uint32_t(data[0]) << 16 | big16(data + 1); }

bool smbResponse(const uint8_t *data, size_t size, bool multiProtocol) {
  if (size < 4 || data[0] != 0) return false;
  const uint32_t frame = big24(data + 1);
  data += 4;
  size -= 4;
  if (multiProtocol && frame >= 69 && size >= 69 && memcmp(data, "\xff" "SMB", 4) == 0)
    return data[4] == 0x72 && !memcmp(data + 5, "\0\0\0\0", 4) && (data[9] & 0x80) &&
      data[32] == 17 && little16(data + 33) == 0;
  if (frame < 128 || size < 128 || memcmp(data, "\xfe" "SMB", 4) != 0 ||
      little16(data + 4) != 64 || little16(data + 12) != 0 || !(data[16] & 1) ||
      memcmp(data + 8, "\0\0\0\0", 4) || memcmp(data + 24, "\0\0\0\0\0\0\0\0", 8) ||
      little16(data + 64) != 65) return false;
  switch (little16(data + 68)) {
    case 0x0202: case 0x0210: case 0x0300: case 0x0302: case 0x0311: return true;
    case 0x02ff: return multiProtocol;
    default: return false;
  }
}

bool tlsServerHello(const uint8_t *data, size_t size) {
  if (size < 47 || data[0] != 22 || data[1] != 3 || data[2] > 3 || data[5] != 2 ||
      data[9] != 3 || data[10] > 3) return false;
  const size_t record = big16(data + 3);
  const size_t length = big24(data + 6);
  if (length < 38 || length + 4 > record || length + 9 > size || data[43] > 32) return false;
  const size_t cipher = 44 + data[43];
  const size_t end = length + 9;
  if (cipher + 3 > end || !big16(data + cipher) || data[cipher + 2] != 0) return false;
  if (cipher + 3 == end) return true;
  if (cipher + 5 > end || big16(data + cipher + 3) != end - (cipher + 5)) return false;
  for (size_t pos = cipher + 5; pos < end;) {
    if (end - pos < 4 || big16(data + pos + 2) > end - pos - 4) return false;
    pos += 4 + big16(data + pos + 2);
  }
  return true;
}

void putLittle16(uint8_t *out, uint16_t value) { out[0] = value; out[1] = value >> 8; }

size_t smbNegotiate(const uint8_t (&random)[32], uint8_t *out) {
  // SMB2 NEGOTIATE with dialects through SMB 3.1.1 and a SHA-512 preauth context.
  constexpr uint8_t messageSize = 158;
  memset(out, 0, messageSize + 4);
  out[3] = messageSize;
  uint8_t *header = out + 4;
  memcpy(header, "\xfe" "SMB", 4);
  header[4] = 64;
  header[14] = 1;
  uint8_t *body = header + 64;
  body[0] = 36;
  body[2] = 5;
  body[4] = 1;
  memcpy(body + 12, random, 16);
  body[28] = 112;
  body[32] = 1;
  constexpr uint16_t dialects[] = {0x0202, 0x0210, 0x0300, 0x0302, 0x0311};
  for (size_t i = 0; i < 5; ++i) putLittle16(body + 36 + i * 2, dialects[i]);
  uint8_t *context = header + 112;
  context[0] = 1;
  context[2] = 38;
  context[8] = 1;
  context[10] = 32;
  context[12] = 1;
  memcpy(context + 14, random, 32);
  return messageSize + 4;
}

size_t multiProtocolNegotiate(uint8_t *out) {
  constexpr char dialects[] = "\x02" "NT LM 0.12\0\x02" "SMB 2.002\0\x02" "SMB 2.???";
  constexpr size_t messageSize = 35 + sizeof(dialects);
  memset(out, 0, messageSize + 4);
  out[3] = messageSize;
  uint8_t *header = out + 4;
  memcpy(header, "\xff" "SMB", 4);
  header[4] = 0x72;
  header[9] = 0x18;
  header[10] = 0x01;
  header[11] = 0xC8;
  putLittle16(header + 33, sizeof(dialects));
  memcpy(header + 35, dialects, sizeof(dialects));
  return messageSize + 4;
}

void netbiosName(uint8_t *out, const char *name, uint8_t suffix) {
  *out++ = 32;
  const size_t length = strlen(name);
  for (size_t i = 0; i < 16; ++i) {
    const uint8_t c = i == 15 ? suffix : i < length ? name[i] : ' ';
    *out++ = 'A' + (c >> 4);
    *out++ = 'A' + (c & 15);
  }
  *out = 0;
}

size_t tlsHello(const uint8_t (&random)[32], uint8_t *out) {
  // Offer TLS 1.2 and 1.3. An empty 1.3 key share permits a HelloRetryRequest.
  constexpr uint8_t suites[] = {0x13,0x01, 0x13,0x02, 0x13,0x03, 0xc0,0x2b, 0xc0,0x2f,
    0xc0,0x2c, 0xc0,0x30, 0xc0,0x09, 0xc0,0x13, 0x00,0x9c, 0x00,0x2f};
  constexpr uint8_t extensions[] = {
    0,43, 0,5, 4,3,4,3,3,                             // supported_versions
    0,10, 0,8, 0,6, 0,29, 0,23, 0,24,                // supported_groups
    0,11, 0,2, 1,0,                                   // ec_point_formats
    0,13, 0,18, 0,16, 8,4, 8,5, 8,6, 4,3, 5,3, 4,1, 5,1, 6,1, // signature_algorithms
    0,51, 0,2, 0,0,                                   // key_share
  };
  constexpr uint8_t bodyLength = 41 + sizeof(suites) + sizeof(extensions);
  const uint8_t header[] = {22,3,1,0,uint8_t(bodyLength+4),1,0,0,bodyLength,3,3};
  uint8_t *cursor = out;
  memcpy(cursor, header, sizeof(header)); cursor += sizeof(header);
  memcpy(cursor, random, sizeof(random)); cursor += sizeof(random);
  *cursor++ = 0; // No session ID.
  *cursor++ = 0;
  *cursor++ = sizeof(suites);
  memcpy(cursor, suites, sizeof(suites)); cursor += sizeof(suites);
  *cursor++ = 1;
  *cursor++ = 0; // Null compression.
  *cursor++ = 0;
  *cursor++ = sizeof(extensions);
  memcpy(cursor, extensions, sizeof(extensions)); cursor += sizeof(extensions);
  return cursor - out;
}

} // namespace

void PortOrder::reset(bool full) { common = 0; remaining = 1; fullScan = full; }
uint16_t PortOrder::next() const {
  if (common < COMMON_COUNT) return hints[common].port;
  return fullScan && remaining <= MAX_PORT ? uint16_t(remaining) : 0;
}
void PortOrder::advance() {
  if (common < COMMON_COUNT) {
    if (++common < COMMON_COUNT) return;
  } else if (remaining <= MAX_PORT) {
    ++remaining;
  }
  while (remaining <= MAX_PORT && hintFor(uint16_t(remaining))) ++remaining;
}
uint32_t PortOrder::total() const { return fullScan ? MAX_PORT : COMMON_COUNT; }

const char *portHint(uint16_t port) {
  if (passiveOnly(port)) return "Raw printing";
  const auto *hint = hintFor(port);
  return hint ? hint->name : nullptr;
}

const char *serviceName(Service service) {
  switch (service) {
    case Service::Http: return "HTTP";
    case Service::Ftp: return "FTP";
    case Service::Telnet: return "TELNET";
    case Service::Smb: return "SMB";
    case Service::Tls: return "TLS";
    case Service::Ssh: return "SSH";
    case Service::Smtp: return "SMTP";
    case Service::Vnc: return "VNC";
    case Service::Rtsp: return "RTSP";
    default: return "OPEN";
  }
}

bool passiveOnly(uint16_t port) { return port >= 9100 && port <= 9107; }

size_t probesFor(uint16_t port, Probe (&probes)[MAX_PROBES]) {
  if (passiveOnly(port)) return 0;
  const auto *hint = hintFor(port);
  const Probe first = hint ? hint->first : Probe::Banner;
  size_t count = 0;
  if (first != Probe::Banner) probes[count++] = first;
  for (auto probe : {Probe::Http, Probe::Smb, Probe::Tls, Probe::Rtsp, Probe::Telnet, Probe::LegacySmb}) {
    if (probe != first) probes[count++] = probe;
  }
  return count;
}

bool ftpGreetingComplete(const uint8_t *data, size_t size) {
  size_t length = lineSize(data, size);
  if (!greetingCode(data, length, "220")) return false;
  do {
    if (length >= 5 && startsWith(data, length, "220 ")) return true;
    data += length;
    size -= length;
  } while ((length = lineSize(data, size)));
  return false;
}

bool netbiosAccepted(const uint8_t *data, size_t size) {
  return size >= 4 && data[0] == 0x82 && !big24(data + 1);
}

Service identify(Probe probe, const uint8_t *data, size_t size) {
  if (!size) return Service::Open;
  switch (probe) {
    case Probe::Banner: return bannerService(data, size);
    case Probe::Http:
      if (statusLine(data, size, "HTTP/1.0 ") || statusLine(data, size, "HTTP/1.1 ")) return Service::Http;
      break;
    case Probe::Ftp:
      if (lineSize(data, size) >= 5 && startsWith(data, size, "215 ")) return Service::Ftp;
      break;
    case Probe::Telnet:
      if (telnetNegotiation(data, size)) return Service::Telnet;
      break;
    case Probe::Smb:
    case Probe::LegacySmb:
      if (smbResponse(data, size, probe == Probe::LegacySmb)) return Service::Smb;
      break;
    case Probe::Tls:
      if (tlsServerHello(data, size)) return Service::Tls;
      break;
    case Probe::Rtsp:
      if (statusLine(data, size, "RTSP/1.0 ") || statusLine(data, size, "RTSP/2.0 ")) return Service::Rtsp;
      break;
    default: break;
  }
  return Service::Open;
}

size_t request(Probe probe, uint32_t ip, uint16_t port, const uint8_t (&random)[32],
               uint8_t (&buffer)[BUFFER_SIZE]) {
  switch (probe) {
    case Probe::Http:
      return snprintf(reinterpret_cast<char *>(buffer), sizeof(buffer),
        "HEAD / HTTP/1.1\r\nHost: %u.%u.%u.%u:%u\r\nConnection: close\r\n\r\n",
        unsigned(ip >> 24), unsigned(ip >> 16 & 255), unsigned(ip >> 8 & 255),
        unsigned(ip & 255), unsigned(port));
    case Probe::Ftp:
      memcpy(buffer, "SYST\r\n", 6);
      return 6;
    case Probe::Telnet:
      buffer[0] = 255; buffer[1] = 253; buffer[2] = 3;
      return 3;
    case Probe::Smb: return smbNegotiate(random, buffer);
    case Probe::LegacySmb: return multiProtocolNegotiate(buffer);
    case Probe::Netbios:
      buffer[0] = 0x81; buffer[1] = 0; buffer[2] = 0; buffer[3] = 68;
      netbiosName(buffer + 4, "*SMBSERVER", 0x20);
      netbiosName(buffer + 38, "WIREDO", 0);
      return 72;
    case Probe::Tls: return tlsHello(random, buffer);
    case Probe::Rtsp: {
      constexpr char options[] = "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n";
      memcpy(buffer, options, sizeof(options) - 1);
      return sizeof(options) - 1;
    }
    default: return 0;
  }
}

} // namespace portScan
