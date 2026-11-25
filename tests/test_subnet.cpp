#include "subnet.h"
#include <assert.h>
#include <stdio.h>
#include <vector>
int main() {
  auto r=localRange(0xC0A8012A,0xFFFFFF00);
  assert(r.prefix==24 && r.count==253 && !r.limited);
  assert(r.contains(0xC0A80101) && !r.contains(r.own) && !r.contains(0xC0A80100) && !r.contains(0xC0A801FF));
  assert(!r.contains(0x08080808));
  r=localRange(0x0A010205,0xFFFF0000);
  assert(r.limited && r.first==0x0A010201 && r.last==0x0A0102FE && r.count==253 && r.prefix==16);
  r=localRange(0xC0A80125,0xFFFFFFF0);assert(r.count==13 && r.prefix==28 && !r.limited);
  assert(!localRange(0xC0A80125,0xFFFFFFFF).count);
  r=localRange(0xC0A80124,0xFFFFFFFE);assert(r.count==1 && r.contains(0xC0A80125));
  assert(!localRange(0xC0A80125,0).count);
  assert(!localRange(0xC0A80125,0xFF00FF00).count);
  assert(!localRange(0x7F000001,0xFF000000).count);
  uint8_t packet[8]={8,0,0,0,0x12,0x34,0,1};
  uint16_t sum=internetChecksum(packet,8);packet[2]=sum>>8;packet[3]=sum;
  assert(internetChecksum(packet,8)==0);packet[7]^=1;assert(internetChecksum(packet,8)!=0);
  uint8_t echo[40]={0x45,0,0,40};echo[9]=1;
  echo[12]=192;echo[13]=168;echo[14]=1;echo[15]=2;
  echo[24]=0x12;echo[25]=0x34;echo[27]=1;
  echo[28]=0x30;echo[29]=0x44;echo[30]=0x48;echo[31]=0x5A;
  echo[35]=200;echo[39]=7;
  sum=internetChecksum(echo+20,20);echo[22]=sum>>8;echo[23]=sum;
  EchoReply reply{};
  assert(decodeEchoReply(echo,40,0x1234,7,0xC0A80102,reply));
  assert(reply.sent==200 && reply.sequence==1);
  assert(!decodeEchoReply(echo,39,0x1234,7,0xC0A80102,reply));
  assert(!decodeEchoReply(echo,40,0x1235,7,0xC0A80102,reply));
  assert(!decodeEchoReply(echo,40,0x1234,8,0xC0A80102,reply));
  assert(!decodeEchoReply(echo,40,0x1234,7,0xC0A80103,reply));
  echo[35]^=1;assert(!decodeEchoReply(echo,40,0x1234,7,0xC0A80102,reply));
  uint32_t random=11;
  for(int i=0;i<40000;++i) {
    random=random*1664525+1013904223;std::vector<uint8_t> bytes(random%120);
    for(auto &b:bytes) {random=random*1664525+1013904223;b=random>>24;}
    decodeEchoReply(bytes.data(),bytes.size(),0x1234,7,0xC0A80102,reply);
  }
  puts("Subnet: local-only bounds, exclusions, window cap, masks and ICMP checksums passed");
}
