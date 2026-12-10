#include "port_scan.h"

#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <vector>

using namespace portScan;

namespace {

constexpr uint32_t OWN=0xc0a80a02, PEER=0xc0a80a15;
constexpr uint16_t FILTERED=13, CUSTOM=49157;
constexpr int FIRST_FD=20;

struct Fixture {
  bool active=false, netbios=false, eof=false;
  uint16_t port=0;
  std::vector<uint8_t> sent, reply;
};

std::array<Fixture,6> sockets;
std::vector<uint16_t> attempts;
std::vector<Match> reported;
int socketCount=0, peakSockets=0, localFailures=0;
bool manyServices=false;

Service listening(uint16_t port) {
  if(manyServices && port>=1000 && port<=1260) return Service::Ssh;
  switch(port) {
    case 80: case CUSTOM: return Service::Http;
    case CUSTOM+1: return Service::Ftp;
    case CUSTOM+2: return Service::Telnet;
    case 139: case 445: case CUSTOM+3: return Service::Smb;
    case CUSTOM+4: return Service::Tls;
    case CUSTOM+5: return Service::Ssh;
    case 8080: case CUSTOM+6: return Service::Smtp;
    case CUSTOM+7: return Service::Vnc;
    case CUSTOM+8: return Service::Rtsp;
    default: return Service::Open;
  }
}

bool accepts(uint16_t port) {
  return listening(port)!=Service::Open || port==65535 || port==9100 || port==9107;
}

Fixture &at(int fd) {
  assert(fd>=FIRST_FD && fd<FIRST_FD+int(sockets.size()) && sockets[fd-FIRST_FD].active);
  return sockets[fd-FIRST_FD];
}

void reply(Fixture &fixture,const char *line) {
  fixture.reply.assign(line,line+strlen(line));
}

std::vector<uint8_t> smbReply(bool legacy=false) {
  std::vector<uint8_t> response(legacy?73:132,0);
  response[3]=response.size()-4;
  response[4]=legacy?0xff:0xfe;
  memcpy(response.data()+5,"SMB",3);
  if(legacy) {
    response[8]=0x72;response[13]=0x80;response[36]=17;
  } else {
    response[8]=64;response[20]=1;response[68]=65;response[72]=0x11;response[73]=3;
  }
  return response;
}

std::vector<uint8_t> tlsReply() {
  std::vector<uint8_t> response(47,0);
  response[0]=22;response[1]=3;response[2]=3;response[4]=42;
  response[5]=2;response[8]=38;response[9]=3;response[10]=3;
  response[44]=0xc0;response[45]=0x2f;
  return response;
}

void initialReply(Fixture &fixture) {
  switch(listening(fixture.port)) {
    case Service::Ftp: reply(fixture,"220-Embedded file service\r\n220 Ready\r\n"); break;
    case Service::Ssh: reply(fixture,"SSH-2.0-Fixture\r\n"); break;
    case Service::Smtp: reply(fixture,"220 fixture ESMTP ready\r\n"); break;
    case Service::Vnc: reply(fixture,"RFB 003.008\n"); break;
    default: break;
  }
}

void answer(Fixture &fixture) {
  const auto &sent=fixture.sent;
  const uint8_t first=sent.front();
  const auto service=listening(fixture.port);
  if(first==22 || first==0 || first==0x81 || first==255) {
    size_t bytes=first==22?5:first==255?3:4;
    if(sent.size()<bytes) return;
    if(first==22) bytes+=uint16_t(sent[3])*256+sent[4];
    if(first==0 || first==0x81) bytes+=uint32_t(sent[1])*65536+uint16_t(sent[2])*256+sent[3];
    if(sent.size()<bytes) return;
    assert(sent.size()==bytes);
    if(first==22 && service==Service::Tls) {
      assert(sent[5]==1 && sent[8]+size_t(9)==sent.size());
      fixture.reply=tlsReply();
    } else if(first==255 && service==Service::Telnet) {
      assert(sent[1]==253 && sent[2]==3);
      fixture.reply={255,251,3};
    } else if(first==0x81 && fixture.port==139) {
      assert(sent[4]==32 && sent[38]==32);
      fixture.reply={0x82,0,0,0};
      fixture.netbios=true;
    } else if(first==0 && service==Service::Smb && (fixture.port!=139 || fixture.netbios)) {
      const bool legacy=fixture.port==139;
      assert(sent[4]==(legacy?0xff:0xfe) && memcmp(sent.data()+5,"SMB",3)==0);
      if(!legacy) {
        assert(sent[68]==36 && sent[70]==5 && sent[96]==112 && sent[116]==1);
        assert(sent[124]==1 && sent[126]==32 && sent[128]==1);
      }
      fixture.reply=smbReply(legacy);
    } else {
      fixture.eof=true;
    }
  } else {
    if(sent.back()!='\n') return;
    const std::string command(sent.begin(),sent.end());
    if((command.compare(0,5,"HEAD ")==0 || command.compare(0,8,"OPTIONS ")==0) &&
      command.find("\r\n\r\n")==std::string::npos) return;
    if(command.compare(0,5,"HEAD ")==0 && service==Service::Http) {
      assert(command.find("HEAD / HTTP/1.1\r\nHost: 192.168.10.21:"+std::to_string(fixture.port)+"\r\n")==0);
      reply(fixture,"HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\n\r\n");
    } else if(command=="SYST\r\n" && service==Service::Ftp) {
      reply(fixture,"215 UNIX Type: L8\r\n");
    } else if(command.compare(0,8,"OPTIONS ")==0 && service==Service::Rtsp) {
      reply(fixture,"RTSP/1.0 200 OK\r\nCSeq: 1\r\n\r\n");
    } else {
      fixture.eof=true;
    }
  }
  fixture.sent.clear();
}

void reset() {
  assert(!socketCount);
  attempts.clear();
  reported.clear();
  peakSockets=localFailures=0;
  manyServices=false;
}

void recordFinding(const Target &host,uint16_t port,Service service) {
  assert(host.ip==PEER);
  Match entry;
  entry.port=port;entry.service=service;
  reported.push_back(entry);
}

Target target() {
  Target result;
  result.ip=PEER;result.epoch=42;result.bssid[0]=2;result.bssid[5]=13;
  return result;
}

uint32_t untilDone(Scanner &scanner,uint32_t now) {
  const auto host=target();
  for(int i=0;i<80000 && scanner.status().phase==Phase::Running;++i,now+=20)
    scanner.tick(now,host.epoch,host.bssid);
  assert(scanner.status().phase!=Phase::Running);
  return now;
}

Service identifyText(Probe probe,const char *text) {
  return identify(probe,reinterpret_cast<const uint8_t *>(text),strlen(text));
}

void testProtocols() {
  assert(identifyText(Probe::Http,"HTTP/1.1 302 Found\r\n")==Service::Http);
  assert(identifyText(Probe::Http,"HTTP/1.0 405 Method not allowed\r\n")==Service::Http);
  assert(identifyText(Probe::Http,"HTTP/1.1 302 Found")==Service::Open);
  assert(identifyText(Probe::Http,"HTTP/1.1 999 BOOM\r\n")==Service::Open);
  assert(identifyText(Probe::Http,"HTTP/1.1 abc Not a status\r\n")==Service::Open);
  assert(identifyText(Probe::Banner,"220 Ready\r\n")==Service::Open);
  assert(identifyText(Probe::Banner,"220 Exim ESMTP\r\n")==Service::Smtp);
  assert(identifyText(Probe::Banner,"220 vsFTPd 3.0\r\n")==Service::Open);
  assert(identifyText(Probe::Banner,"220 ProFTPD FTP server\r\n")==Service::Ftp);
  assert(identifyText(Probe::Banner,"220 notftp.example\r\n")==Service::Open);
  assert(identifyText(Probe::Banner,"RFB 00A.008\n")==Service::Open);
  assert(identifyText(Probe::Banner,"router login:\r\n")==Service::Open);
  assert(identifyText(Probe::Ftp,"530 Login required\r\n")==Service::Open);
  const uint8_t telnet[]={255,253,1}, escaped[]={255,255,253,1}, binary[]={0,255,253,1};
  assert(identify(Probe::Banner,telnet,sizeof(telnet))==Service::Telnet);
  assert(identify(Probe::Telnet,telnet,2)==Service::Open);
  assert(identify(Probe::Telnet,escaped,sizeof(escaped))==Service::Open);
  assert(identify(Probe::Banner,binary,sizeof(binary))==Service::Open);
  const uint8_t denied[]={0x83,0,0,1,0x82};
  assert(!netbiosAccepted(denied,sizeof(denied)) && !netbiosAccepted(denied,3));
  auto smb=smbReply();
  for(size_t size=0;size<smb.size();++size) assert(identify(Probe::Smb,smb.data(),size)==Service::Open);
  assert(identify(Probe::Smb,smb.data(),smb.size())==Service::Smb);
  smb[28]=7; // A mismatched message identifier.
  assert(identify(Probe::Smb,smb.data(),smb.size())==Service::Open);
  auto tls=tlsReply();
  for(size_t size=0;size<tls.size();++size) assert(identify(Probe::Tls,tls.data(),size)==Service::Open);
  assert(identify(Probe::Tls,tls.data(),tls.size())==Service::Tls);
  tls[43]=255;
  assert(identify(Probe::Tls,tls.data(),tls.size())==Service::Open);
  assert(portHint(443) && !portHint(CUSTOM));
  assert(passiveOnly(9100) && passiveOnly(9107) && !passiveOnly(9108));
}

void testScan() {
  reset();
  const auto host=target();
  Scanner scanner;
  localFailures=2;
  scanner.start(1,host,OWN,false,0xfffffff0);
  scanner.tick(0xfffffff0,host.epoch,host.bssid);
  assert(attempts.empty() && scanner.status().tested==0);
  auto now=untilDone(scanner,4);
  assert(scanner.status().phase==Phase::Complete);
  const auto quick=attempts;
  assert(scanner.status().open==5 && quick.size()==scanner.status().total);
  assert(quick[0]==80 && quick[1]==443 && quick[2]==8080);
  assert(!socketCount && peakSockets<=6);

  reset();
  scanner.start(2,host,OWN,true,now,recordFinding);
  untilDone(scanner,now);
  assert(scanner.status().phase==Phase::Complete);
  assert(scanner.status().tested==MAX_PORT && scanner.status().total==MAX_PORT);
  assert(std::equal(quick.begin(),quick.end(),attempts.begin()));
  // The initial attempt on a port occurs once. Later attempts are limited to open ports.
  std::array<unsigned,MAX_PORT+1> occurrences{};
  for(uint16_t port:attempts) ++occurrences[port];
  for(uint32_t port=1;port<=MAX_PORT;++port) {
    assert(occurrences[port]>=1);
    if(!accepts(port) || passiveOnly(port)) assert(occurrences[port]==1);
  }
  assert(scanner.status().open==16 && !socketCount && peakSockets<=6);
  assert(reported.size()==scanner.status().open);
  std::sort(reported.begin(),reported.end(),[](const Match &a,const Match &b){return a.port<b.port;});
  uint16_t previous=0;
  for(uint32_t page=0;page<4;++page) {
    scanner.showPage(page);
    assert(scanner.status().page.index==page);
    for(unsigned row=0;row<scanner.status().page.count;++row) {
      const Match &entry=scanner.status().page.rows[row];
      assert(entry.port>previous && entry.service==listening(entry.port));
      assert(reported[page*ROWS+row].port==entry.port && reported[page*ROWS+row].service==entry.service);
      previous=entry.port;
    }
  }
  assert(previous==65535);
}

void testStopAndSession() {
  reset();
  auto host=target();
  Scanner scanner;
  scanner.start(100,host,OWN,true,0,recordFinding);
  scanner.tick(0,host.epoch,host.bssid);
  scanner.tick(20,host.epoch,host.bssid);
  assert(socketCount && scanner.status().open==1);
  scanner.stop(99,Phase::Stopped);
  assert(scanner.status().phase==Phase::Running);
  scanner.stop(100,Phase::Stopped);
  scanner.showPage(0);
  assert(!socketCount && scanner.status().phase==Phase::Stopped && scanner.status().page.rows[0].port==80);
  assert(reported.size()==1 && reported[0].port==80 && reported[0].service==Service::Open);
  auto sent=attempts.size();
  scanner.tick(1000,host.epoch,host.bssid);
  assert(attempts.size()==sent);

  scanner.start(101,host,OWN,true,0);
  scanner.tick(0,host.epoch,host.bssid);
  assert(socketCount==1);
  host.bssid[4]=1;
  scanner.tick(20,host.epoch,host.bssid);
  assert(!socketCount && scanner.status().phase==Phase::LinkLost);
  scanner.clear(101);
  assert(scanner.status().phase==Phase::Idle && !scanner.status().open);

  host=target();
  scanner.start(102,host,OWN,true,0);
  scanner.tick(0,host.epoch+1,host.bssid);
  assert(!socketCount && scanner.status().phase==Phase::LinkLost);

  localFailures=300;
  scanner.start(103,host,OWN,true,0);
  untilDone(scanner,0);
  assert(!socketCount && scanner.status().phase==Phase::ResourceError && !scanner.status().tested);
}

void testDetailLimit() {
  reset();
  manyServices=true;
  auto host=target();
  Scanner scanner;
  scanner.start(200,host,OWN,true,0);
  for(uint32_t now=0;now<40000;now+=20) scanner.tick(now,host.epoch,host.bssid);
  assert(scanner.status().open>=261 && scanner.status().detailLimit);
  scanner.showPage(51);
  assert(scanner.status().page.count==5);
  scanner.stop(200,Phase::Stopped);
  assert(!socketCount);
}

} // namespace

extern "C" int __wrap_socket(int family,int type,int protocol) {
  assert(family==AF_INET && type==SOCK_STREAM && protocol==IPPROTO_TCP);
  if(localFailures>0) {--localFailures;errno=EMFILE;return -1;}
  for(size_t i=0;i<sockets.size();++i) if(!sockets[i].active) {
    sockets[i]={};sockets[i].active=true;
    peakSockets=std::max(peakSockets,++socketCount);
    return FIRST_FD+i;
  }
  assert(false && "More than six sockets opened");
  return -1;
}

extern "C" int __wrap_fcntl(int fd,int,...) {at(fd);return 0;}

extern "C" int __wrap_bind(int fd,const sockaddr *address,socklen_t size) {
  at(fd);
  assert(size==sizeof(sockaddr_in));
  assert(ntohl(reinterpret_cast<const sockaddr_in *>(address)->sin_addr.s_addr)==OWN);
  return 0;
}

extern "C" int __wrap_connect(int fd,const sockaddr *address,socklen_t size) {
  assert(size==sizeof(sockaddr_in));
  const auto &destination=*reinterpret_cast<const sockaddr_in *>(address);
  assert(ntohl(destination.sin_addr.s_addr)==PEER);
  auto &fixture=at(fd);
  fixture.port=ntohs(destination.sin_port);
  assert(fixture.port!=0);
  attempts.push_back(fixture.port);
  initialReply(fixture);
  errno=EINPROGRESS;
  return -1;
}

extern "C" int __wrap_select(int count,fd_set *,fd_set *writers,fd_set *,timeval *timeout) {
  assert(timeout->tv_sec==0 && timeout->tv_usec==0 && FD_ISSET(count-1,writers));
  return at(count-1).port==FILTERED?0:1;
}

extern "C" int __wrap_getsockopt(int fd,int level,int name,void *output,socklen_t *size) {
  assert(level==SOL_SOCKET && name==SO_ERROR && *size==sizeof(int));
  *static_cast<int *>(output)=accepts(at(fd).port)?0:ECONNREFUSED;
  return 0;
}

extern "C" ssize_t __wrap_send(int fd,const void *bytes,size_t size,int) {
  auto &fixture=at(fd);
  assert(!passiveOnly(fixture.port) && size);
  const auto *data=static_cast<const uint8_t *>(bytes);
  size=std::min(size,size_t(23));
  fixture.sent.insert(fixture.sent.end(),data,data+size);
  answer(fixture);
  return size;
}

extern "C" ssize_t __wrap_recv(int fd,void *output,size_t size,int) {
  auto &fixture=at(fd);
  size=std::min({size,fixture.reply.size(),size_t(13)});
  if(size) {
    memcpy(output,fixture.reply.data(),size);
    fixture.reply.erase(fixture.reply.begin(),fixture.reply.begin()+size);
    return size;
  }
  if(fixture.eof) return 0;
  errno=EAGAIN;
  return -1;
}

extern "C" int __wrap_close(int fd) {
  at(fd).active=false;
  --socketCount;
  return 0;
}

int main() {
  testProtocols();
  testScan();
  testStopAndSession();
  testDetailLimit();
  puts("Port scan: full and quick coverage, service fixtures, cancellation, session guards and limits passed");
}
