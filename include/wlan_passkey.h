#pragma once
#include <stddef.h>

constexpr size_t WLAN_PASSKEY_MAX=64;

inline bool wlanPasskeyValid(const char *key) {
  size_t len=0;
  bool hex=true;
  for(;key[len];++len) {
    char c=key[len];
    if(len==WLAN_PASSKEY_MAX || c<' ' || c>'~') return false;
    hex &= (c>='0' && c<='9') || (c>='A' && c<='F') || (c>='a' && c<='f');
  }
  return len>=8 && (len<WLAN_PASSKEY_MAX || hex);
}

inline void erasePasskey(void *memory,size_t size) {
  volatile auto *bytes=static_cast<volatile unsigned char *>(memory);
  while(size--) *bytes++=0;
}
