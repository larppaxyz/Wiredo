#include "frame_parser.h"
#include <assert.h>
#include <stdio.h>
#include <vector>

int main() {
  FrameSource source{};
  const uint8_t transmitter[6]={0x02,0x11,0x22,0x33,0x44,0x55};
  std::vector<uint8_t> frame(24,0);
  memcpy(frame.data()+10,transmitter,6);
  memset(frame.data()+4,0xFF,6); // Broadcast receiver must not become a contact.
  frame[0]=0x08;frame[1]=0x01; // Data: station -> distribution system.
  assert(parseFrameSource(frame.data(),frame.size(),source));
  assert(!memcmp(source.mac,transmitter,6) && source.kind==CLIENT);
  frame[1]=0x02; // Data: AP -> station.
  assert(parseFrameSource(frame.data(),frame.size(),source) && source.kind==ACCESS_POINT);
  frame[1]=0x03; // Four-address data still uses address 2 as transmitter.
  frame.resize(30);
  assert(parseFrameSource(frame.data(),frame.size(),source) && !memcmp(source.mac,transmitter,6));
  frame[0]=0x80;frame[1]=0; // Beacon with an SSID tag.
  frame.resize(41);frame[36]=0;frame[37]=3;
  memcpy(frame.data()+16,transmitter,6);
  memcpy(frame.data()+38,"Lab",3);
  assert(parseFrameSource(frame.data(),frame.size(),source));
  assert(source.kind==ACCESS_POINT && source.advertised && source.ssidLength==3 &&
    !memcmp(source.ssid,"Lab",3) && !memcmp(source.bssid,transmitter,6));
  frame[37]=32; // Truncated tag: retain source, do not read beyond the frame.
  assert(parseFrameSource(frame.data(),frame.size(),source) && !source.advertised);
  frame[37]=3;memset(frame.data()+38,0,3); // Hidden SSID padded with zeroes.
  assert(parseFrameSource(frame.data(),frame.size(),source) && source.advertised && !source.ssidLength);
  frame[0]=0x40;frame[37]=3; // Probe request SSIDs are deliberately discarded.
  assert(parseFrameSource(frame.data(),frame.size(),source) && source.kind==CLIENT && !source.advertised);
  frame[0]=0xD4;frame.resize(10); // ACK carries a receiver, not a transmitter.
  assert(!parseFrameSource(frame.data(),frame.size(),source));
  frame[0]=0xB4;frame.resize(16);memcpy(frame.data()+10,transmitter,6); // RTS has TA.
  assert(parseFrameSource(frame.data(),frame.size(),source) && !memcmp(source.mac,transmitter,6));
  frame[0]=0xC4; // CTS has no TA, even if the buffer is longer.
  assert(!parseFrameSource(frame.data(),frame.size(),source));
  frame[0]=0x08;frame.resize(24);frame[10]=0xFF;
  assert(!parseFrameSource(frame.data(),frame.size(),source));
  memset(frame.data()+10,0,6);
  assert(!parseFrameSource(frame.data(),frame.size(),source));
  assert(!parseFrameSource(nullptr,100,source));
  // Exercise malformed and short packets under ASan/UBSan with exact-size buffers.
  uint32_t random=17;
  for(int trial=0;trial<40000;++trial) {
    random=random*1664525+1013904223;
    std::vector<uint8_t> bytes(random%256);
    for(auto &v:bytes) {random=random*1664525+1013904223;v=random>>24;}
    parseFrameSource(bytes.data(),bytes.size(),source);
  }
  puts("Frame parser: transmitter classification, malformed packets, bounds and payload exclusion passed");
}
