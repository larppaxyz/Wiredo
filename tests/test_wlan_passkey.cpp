#include "wlan_passkey.h"
#include <cassert>
#include <cstring>
#include <string>

int main() {
  assert(!wlanPasskeyValid(""));
  assert(!wlanPasskeyValid("1234567"));
  assert(wlanPasskeyValid(" pAss12!"));
  assert(!wlanPasskeyValid("pass\tword"));
  assert(!wlanPasskeyValid("password\x80"));
  assert(wlanPasskeyValid(std::string(63,'z').c_str()));
  assert(wlanPasskeyValid(std::string(64,'a').c_str()));
  assert(!wlanPasskeyValid(std::string(64,'z').c_str()));
  assert(!wlanPasskeyValid(std::string(65,'a').c_str()));
  char buffer[]="temporary-secret";
  erasePasskey(buffer,sizeof(buffer));
  const char empty[sizeof(buffer)]={};
  assert(!memcmp(buffer,empty,sizeof(buffer)));
}
