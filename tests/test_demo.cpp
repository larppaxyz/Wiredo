#include "demo.h"
#include <initializer_list>
#include <assert.h>
#include <stdio.h>

int main() {
  DemoDirector d;d.begin(1000,17);
  for(uint32_t now: {60999u,61000u,3600000u,86400000u})
    assert(d.tick(now)==DemoAction::NONE && d.mode==DemoMode::MANUAL);
  assert(d.cycle(100000000)==DemoMode::AUTO);
  assert(d.tick(100000000,true)==DemoAction::NONE);
  assert(d.tick(100000000)==DemoAction::AUTO_HUNT);
  uint32_t end=d.due;assert(end>=100010000 && end<=100018000);
  assert(d.tick(end-1)==DemoAction::NONE);
  assert(d.tick(end)==DemoAction::RADAR);
  assert(d.tick(d.due)==DemoAction::AUTO_HUNT);
  d.noTarget(d.due);assert(!d.autoHunting);
  assert(d.cycle(200000000)==DemoMode::ACTOR);
  DemoAction plan[]={DemoAction::TOOLS,DemoAction::DIAG,DemoAction::TOOLS,DemoAction::RADAR,DemoAction::LIST,DemoAction::TARGET,DemoAction::ZERO,
    DemoAction::HUNT,DemoAction::BACK,DemoAction::CYCLE,DemoAction::RADAR};
  for(auto action:plan) {assert(d.tick(d.due-1)==DemoAction::NONE);assert(d.tick(d.due)==action);}
  assert(d.next()==DemoAction::TOOLS);
  assert(d.cycle(300000000)==DemoMode::MANUAL);
  assert(d.tick(400000000)==DemoAction::NONE);
  d.begin(0xFFFFF000u,1);assert(d.tick(uint32_t(0xFFFFF000u+60000))==DemoAction::NONE);
  d.cycle(0xFFFFFF00u);assert(d.tick(0xFFFFFF00u)==DemoAction::AUTO_HUNT);
  assert(d.tick(d.due)==DemoAction::RADAR);
  LogoTap tap;
  assert(tap.update(true,true,100)==TapEvent::NONE);
  assert(tap.update(false,false,150)==TapEvent::NONE); // Resistive-touch dropout grace.
  tap.update(true,true,180);
  assert(tap.update(false,false,300)==TapEvent::TAPPED);
  assert(tap.update(false,false,500)==TapEvent::NONE); // Exactly one cycle per press.
  tap.update(true,true,1000);
  assert(tap.update(true,true,8000)==TapEvent::NONE); // Holding no longer activates a demo.
  assert(tap.update(false,false,8200)==TapEvent::TAPPED);
  tap.update(true,true,9000);
  assert(tap.update(true,false,9100)==TapEvent::CANCELLED);
  assert(tap.update(true,true,15000)==TapEvent::NONE);
  assert(tap.update(false,false,15200)==TapEvent::NONE);
  tap.update(true,true,16000);assert(tap.update(false,false,16200)==TapEvent::TAPPED);
  puts("Modes: manual never times out; explicit Manual/Auto/Demo cycle; auto timing; tap-on-release, drift and rollover passed");
}
