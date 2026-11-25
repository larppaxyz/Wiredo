#include "mac_vendor.h"
#include <string.h>

namespace {
uint64_t littleEndian(const uint8_t *bytes,int count) {
  uint64_t value=0;
  while(count) value=(value<<8)|bytes[--count];
  return value;
}
}

const char *lookupMacVendor(const uint8_t *data,size_t size,const uint8_t *mac) {
  if(!hasHostMac(mac) || (mac[0]&2) || size<12) return nullptr;
  const uint8_t *starts[3];
  uint32_t counts[3];
  size_t names=12;
  for(int i=0;i<3;++i) {
    counts[i]=littleEndian(data+i*4,4);
    if(counts[i]>(size-names)/8) return nullptr;
    starts[i]=data+names;
    names+=size_t(counts[i])*8;
  }
  uint64_t first40=0;
  for(int i=0;i<5;++i) first40=(first40<<8)|mac[i];
  const uint64_t keys[]={first40>>16,first40>>12,first40>>4};
  for(int table=2;table>=0;--table) {
    uint32_t lo=0,hi=counts[table];
    while(lo<hi) {
      uint32_t mid=lo+(hi-lo)/2;
      const uint8_t *entry=starts[table]+size_t(mid)*8;
      uint64_t key=littleEndian(entry+3,5);
      if(key<keys[table]) lo=mid+1;
      else if(key>keys[table]) hi=mid;
      else {
        size_t offset=littleEndian(entry,3);
        if(offset>=size-names) return nullptr;
        const char *label=reinterpret_cast<const char *>(data+names+offset);
        return memchr(label,0,size-names-offset)?label:nullptr;
      }
    }
  }
  return nullptr;
}

#ifdef ARDUINO
extern const uint8_t vendorStart[] asm("_binary_data_mac_vendors_bin_start");
extern const uint8_t vendorEnd[] asm("_binary_data_mac_vendors_bin_end");

const char *macVendor(const uint8_t *mac) {
  return lookupMacVendor(vendorStart,reinterpret_cast<uintptr_t>(vendorEnd)-reinterpret_cast<uintptr_t>(vendorStart),mac);
}
#endif
