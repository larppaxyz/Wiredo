#include "camera_protocol.h"
#include "camera_image.h"
#include "camera_marks.h"
#include "reverse_dns.h"
#include <cassert>
#include <cstring>
#include <initializer_list>

int main() {
  assert(c200Hostname("C200-12AB.home") && c200Hostname("c200_kitchen"));
  assert(!c200Hostname("") && !c200Hostname("C20") && !c200Hostname("host-C200") && !c200Hostname("C210"));
  uint8_t sample[CAMERA_JPEG_LIMIT];
  for(size_t i=0;i<sizeof(sample);++i) sample[i]=uint8_t((i*37+i/2048)%255);
  CameraImage image;
  assert(image.append(sample,2000) && image.append(sample+2000,sizeof(sample)-2000));
  assert(image.size()==sizeof(sample));
  uint8_t output[1024];
  for(size_t i=1000;i<sizeof(sample);i+=sizeof(output)) {
    size_t read=image.read(i,output,sizeof(output));
    assert(i+read<=sizeof(sample) && read>0 && !memcmp(output,sample+i,read));
  }
  assert(image.read(2000,nullptr,200)==200 && image.read(image.size(),output,1)==0);

  CameraMarks marks;
  const uint8_t ap1[]={2,0,0,0,0,1},ap2[]={2,0,0,0,0,2};
  constexpr uint32_t address=0xC0A80105;
  marks.checked(ap1,address,100,false);
  assert(marks.size()==0);
  marks.observe(ap1,address,101);
  marks.observe(ap2,address,102);
  assert(marks.size()==2 && !marks.find(ap1,address,102)->retrieved);
  marks.checked(ap1,address,103,true);
  marks.observe(ap1,address,104);
  assert(marks.find(ap1,address,104)->retrieved && !marks.find(ap2,address,104)->retrieved);
  marks.checked(ap1,address,105,false);
  assert(!marks.find(ap1,address,105)->retrieved);
  assert(!marks.find(ap1,address,105+CAMERA_MARK_LIFETIME));
  marks.clear();
  assert(marks.size()==0);

  CameraUrl url;
  constexpr uint32_t local=0xC0A80105, mask=0xFFFFFF00;
  assert(parseCameraUrl("http://192.168.1.5:8080/fixture.jpg?size=320x240",url));
  assert(url.ip==local && url.port==8080 && !strcmp(url.path,"/fixture.jpg?size=320x240"));
  assert(parseCameraUrl("http://192.168.1.5/hello%20world.jpg",url) && url.port==80);
  for(auto *invalid:{"https://192.168.1.5/p.jpg","http://camera.local/p.jpg","http://192.168.1.5",
    "http://192.168.1.5:0/p.jpg","http://192.168.1.5:65536/p.jpg","http://192.168.1.300/p.jpg",
    "http://192.168.001.5/p.jpg","http://192.168.1.5/p.jpg#part","http://192.168.1.5/p\r\nInjected",
    "http://192.168.1.5:80@192.168.1.2/p.jpg","http://user:pass@192.168.1.5/p.jpg","http://192.168.1.5/p%xx"})
    assert(!parseCameraUrl(invalid,url));
  assert(cameraPeer(local,0xC0A80102,mask));
  for(uint32_t invalid:{0u,0xC0A80100u,0xC0A801FFu,0xC0A80205u,0xC0A80102u,0xE00000FBu})
    assert(!cameraPeer(invalid,0xC0A80102,mask));

  constexpr char match[]="<S:Envelope><S:Header><A:RelatesTo> uuid:test </A:RelatesTo>"
    "<A:Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/ProbeMatches</A:Action>"
    "</S:Header><S:Body><d:ProbeMatches><d:ProbeMatch><d:Types>tds:Device dn:NetworkVideoTransmitter</d:Types>"
    "<d:XAddrs>http://192.168.1.5/service</d:XAddrs></d:ProbeMatch></d:ProbeMatches></S:Body></S:Envelope>";
  assert(onvifProbeMatch(match,sizeof(match)-1,"uuid:test"));
  assert(!onvifProbeMatch(match,sizeof(match)-1,"uuid:unrelated"));
  size_t beforeAddress=strstr(match,"<d:XAddrs>")-match;
  for(size_t i=0;i<beforeAddress;++i) assert(!onvifProbeMatch(match,i,"uuid:test"));
  constexpr char other[]="<RelatesTo>uuid:test</RelatesTo>"
     "<Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/ProbeMatches</Action>"
     "<Types>tds:Device</Types><XAddrs>http://192.168.1.5/service</XAddrs>";
  assert(!onvifProbeMatch(other,sizeof(other)-1,"uuid:test"));
  constexpr char generic[]="<RelatesTo>uuid:test</RelatesTo>"
    "<Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/ProbeMatches</Action>"
    "<Types>tds:Device</Types><Scopes>onvif://www.onvif.org/Profile/Streaming</Scopes>"
    "<XAddrs>http://192.168.1.5/service</XAddrs>";
  assert(onvifProbeMatch(generic,sizeof(generic)-1,"uuid:test"));
  constexpr char ssdp[]="HTTP/1.1 200 OK\r\n"
    "ST: urn:schemas-upnp-org:device:DigitalSecurityCamera:1\r\n"
    "LOCATION: http://192.168.1.5/description\r\n\r\n";
  assert(ssdpCameraMatch(ssdp,sizeof(ssdp)-1));
  assert(!ssdpCameraMatch(ssdp,sizeof(ssdp)-4));
  constexpr char router[]="HTTP/1.1 200 OK\r\nST: upnp:rootdevice\r\nLOCATION: http://192.168.1.1/\r\n\r\n";
  assert(!ssdpCameraMatch(router,sizeof(router)-1));
  uint8_t dns[reverseDNS::QUERY_SIZE];
  assert(reverseDNS::ptrQuery(dns,RTSP_SERVICE,0x1234,true)>0 && dns[0]==0x12 && dns[1]==0x34 && !dns[2]);
  assert(!reverseDNS::ptrQuery(dns,"a-name-too-long-for-this-bounded-dns-query-buffer.local",1,true));

  size_t length;
  uint16_t status;
  auto parse=[&](const char *response){return parseCameraHeader(response,strlen(response),status,length);};
  assert(parse("HTTP/1.0 200 OK\r\ncontent-type: Image/JPEG\r\nContent-Length: 42\r\n\r\n")==CAMERA_HEADER_OK);
  assert(status==200 && length==42);
  assert(parse("HTTP/1.0 200 OK\r\nContent-Type: image/jpeg\r\n\r\n")==CAMERA_HEADER_OK && !length);
  assert(parse("HTTP/1.1 302 Found\r\nLocation: http://1.1.1.1/\r\n\r\n")==CAMERA_HEADER_HTTP && status==302);
  assert(parse("HTTP/1.1 401 Unauthorized\r\n\r\n")==CAMERA_HEADER_HTTP && status==401);
  assert(parse("HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: 24577\r\n\r\n")==CAMERA_HEADER_SIZE);
  assert(parse("HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace\r\n\r\n")==CAMERA_HEADER_FORMAT);
  assert(parse("HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nTransfer-Encoding: chunked\r\n\r\n")==CAMERA_HEADER_FORMAT);
  assert(parse("HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\n")==CAMERA_HEADER_BAD);
}
