#pragma once
#include <stdint.h>
#include <stddef.h>

namespace reverseDNS {
constexpr size_t QUERY_SIZE=48;
constexpr uint16_t DNS_PORT=53,MDNS_PORT=5353;
constexpr uint32_t MDNS_ADDRESS=0xE00000FB;
enum Answer { UNRELATED,NO_NAME,HOSTNAME };

size_t query(uint8_t (&packet)[QUERY_SIZE],uint32_t ip,uint16_t id,bool multicast);
size_t ptrQuery(uint8_t (&packet)[QUERY_SIZE],const char *name,uint16_t id,bool multicast);
Answer answer(const uint8_t *packet,size_t length,uint32_t ip,uint16_t id,
              char *hostname,size_t capacity);
Answer ptrAnswer(const uint8_t *packet,size_t length,const char *name,uint16_t id,
                 char *target,size_t capacity);
}
