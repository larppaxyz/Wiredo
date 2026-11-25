#include "mac_vendor.h"
#include "reverse_dns.h"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <vector>

namespace {
constexpr uint32_t IP=0xC0A80119; // 192.168.1.25
constexpr uint16_t ID=0x4567;

void testDns() {
  uint8_t query[reverseDNS::QUERY_SIZE];
  size_t length=reverseDNS::query(query,IP,ID,false);
  const uint8_t expected[]={2,'2','5',1,'1',3,'1','6','8',3,'1','9','2',
    7,'i','n','-','a','d','d','r',4,'a','r','p','a',0,0,12,0,1};
  assert(length==12+sizeof(expected) && query[2]==1 && !memcmp(query+12,expected,sizeof(expected)));
  char name[33]{};
  std::vector<uint8_t> reply(query,query+length);
  reply[2]=0x81;reply[3]=0x80;reply[7]=2;
  const uint8_t records[]={
    0xC0,12,0,16,0,1,0,0,0,60,0,7,6,'a','b','c','d','e','f', // unrelated TXT
    0xC0,12,0,12,0,1,0,0,0,60,0,15,7,'p','r','i','n','t','e','r',5,'l','o','c','a','l',0};
  reply.insert(reply.end(),std::begin(records),std::end(records));
  auto decode=[&](uint16_t id=ID,uint32_t ip=IP) {
    return reverseDNS::answer(reply.data(),reply.size(),ip,id,name,sizeof(name));
  };
  assert(decode()==reverseDNS::HOSTNAME && !strcmp(name,"printer.local"));
  assert(decode(ID+1)==reverseDNS::UNRELATED);
  assert(decode(ID,IP+1)==reverseDNS::UNRELATED);
  assert(reverseDNS::answer(reply.data(),reply.size(),IP,ID,name,5)==reverseDNS::HOSTNAME && !strcmp(name,"prin"));
  for(size_t size=0;size<reply.size();++size)
    assert(reverseDNS::answer(reply.data(),size,IP,ID,name,sizeof(name))!=reverseDNS::HOSTNAME);
  reply[3]=0x83;
  assert(decode()==reverseDNS::NO_NAME);
  reply[3]=0x80;

  // Replace the PTR data with a compressed target and reject a circular pointer.
  reply.resize(reply.size()-15);
  reply.back()=2;
  reply.push_back(0xC0);reply.push_back(12);
  assert(decode()==reverseDNS::HOSTNAME && !strcmp(name,"25.1.168.192.in-addr.arpa"));
  reply.back()=uint8_t(reply.size()-2);
  assert(decode()==reverseDNS::UNRELATED);

  assert(reverseDNS::query(query,0xFFFFFFFF,ID,true)<=sizeof(query) && query[2]==0);
  std::mt19937 generator(5);
  for(int i=0;i<4000;++i) {
    auto malformed=reply;
    for(int j=0;j<3;++j) malformed[generator()%malformed.size()]=uint8_t(generator());
    reverseDNS::answer(malformed.data(),malformed.size(),IP,ID,name,sizeof(name));
  }
}

void testVendors() {
  std::ifstream blob("data/mac_vendors.bin",std::ios::binary);
  const std::vector<uint8_t> registry((std::istreambuf_iterator<char>(blob)),std::istreambuf_iterator<char>());
  assert(!registry.empty());
  const uint8_t raspberry[]={0xB8,0x27,0xEB,1,2,3};
  const uint8_t medium[]={0xC8,0x5C,0xE2,0x70,1,2};
  const uint8_t small[]={0x8C,0x1F,0x64,0xAF,0xA0,1};
  const uint8_t local[]={0xBA,0x27,0xEB,1,2,3};
  const uint8_t group[]={0xB9,0x27,0xEB,1,2,3};
  const uint8_t zero[6]={};
  auto vendor=[&](const uint8_t *mac){return lookupMacVendor(registry.data(),registry.size(),mac);};
  assert(vendor(raspberry) && strstr(vendor(raspberry),"Raspberry Pi"));
  assert(vendor(medium) && strstr(vendor(medium),"SYNERGY"));
  assert(vendor(small) && strstr(vendor(small),"DATA ELECTRONIC"));
  assert(hasHostMac(local) && !vendor(local));
  assert(!hasHostMac(group) && !vendor(group));
  assert(!hasHostMac(zero) && !vendor(zero));
  assert(!lookupMacVendor(registry.data(),16,raspberry));
}
}

int main() {
  testDns();
  testVendors();
}
