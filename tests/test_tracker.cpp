#include "tracker.h"
#include <assert.h>
#include <stdio.h>

int main() {
  SignalTracker t;t.reset(-70,10,0);
  assert(!t.trendReady());
  for(uint32_t i=1;i<=8;++i) t.update(i<=4?-70:-63,i<=4?-70:-63,10+i,i*250,i*250);
  assert(t.trend()>6 && t.observations==8 && t.strongest==-63 && t.weakest==-70);
  assert(t.trendReady());
  t.zero();assert(t.baseline==-63);
  uint32_t before=t.observations;
  t.update(-63,-63,18,2000,5000);
  assert(t.samples[t.count-1]==SignalTracker::GAP && t.rate==0 && t.observations==before);
  assert(!t.trendReady());
  t.update(-40,-40,19,5250,5250,true);
  assert(t.samples[t.count-1]==SignalTracker::GAP && t.observations==before);
  t.reset(-55,0,0);
  for(uint32_t i=1;i<=8;++i) t.update(i<=4?-55:-64,i<=4?-55:-64,i,i*250,i*250);
  assert(t.trend()<-8);
  for(uint32_t i=9;i<100;++i) t.update(-60,-60,i,i*250,i*250);
  assert(t.count==SignalTracker::CAPACITY && t.trend()==0);
  // A reset observation counter must not underflow into billions of observations.
  before=t.observations;t.update(-60,-60,2,25000,25000);
  assert(t.observations==before+2);
  // Time comparisons remain valid across millis() rollover.
  t.reset(-60,0,0xFFFFFF00u);t.update(-58,-58,1,0x00000100u,0x00000100u);
  assert(t.count==2 && t.samples[0]==SignalTracker::GAP && t.observations==1);
  puts("Signal tracker: trends, baseline, stale/held gaps, counters, retention and rollover passed");
}
