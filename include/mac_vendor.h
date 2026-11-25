#pragma once
#include <stddef.h>
#include <stdint.h>

inline bool hasHostMac(const uint8_t *mac) {
  return !(mac[0]&1) && (mac[0] || mac[1] || mac[2] || mac[3] || mac[4] || mac[5]);
}

// The three flash tables have sorted 24-, 28- and 36-bit prefixes. Each
// little-endian entry packs a prefix above a three-byte string offset.
const char *lookupMacVendor(const uint8_t *data,size_t size,const uint8_t *mac);
const char *macVendor(const uint8_t *mac);
