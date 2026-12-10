#pragma once
#include <stdint.h>

enum class DemoMode { MANUAL, AUTO, ACTOR };
enum class DemoAction { NONE, AUTO_HUNT, RADAR, TOOLS, DIAG, LIST, TARGET, ZERO, HUNT, BACK, CYCLE };

static constexpr DemoAction ACTOR_PLAN[]={DemoAction::TOOLS,DemoAction::DIAG,DemoAction::TOOLS,
  DemoAction::RADAR,DemoAction::LIST,DemoAction::TARGET,DemoAction::ZERO,DemoAction::HUNT,
  DemoAction::BACK,DemoAction::CYCLE,DemoAction::RADAR};

struct DemoDirector {
  DemoMode mode=DemoMode::MANUAL;
  uint32_t lastActivity=0,due=0,randomState=1;
  uint8_t phase=0;
  bool autoHunting=false;
  void begin(uint32_t now,uint32_t seed) {mode=DemoMode::MANUAL;phase=0;autoHunting=false;lastActivity=now;randomState=seed?seed:1;}
  uint32_t random(uint32_t low,uint32_t high) {
    randomState^=randomState<<13;randomState^=randomState>>17;randomState^=randomState<<5;
    return low+randomState%(high-low+1);
  }
  void activity(uint32_t now) {lastActivity=now;}
  void stop(uint32_t now) {mode=DemoMode::MANUAL;lastActivity=now;autoHunting=false;}
  void actor(uint32_t now) {mode=DemoMode::ACTOR;phase=0;autoHunting=false;due=now+random(4000,7000);}
  void automatic(uint32_t now) {mode=DemoMode::AUTO;autoHunting=false;due=now;}
  DemoMode cycle(uint32_t now) {
    if(mode==DemoMode::MANUAL) automatic(now);
    else if(mode==DemoMode::AUTO) actor(now);
    else stop(now);
    return mode;
  }
  DemoAction next() const {return ACTOR_PLAN[phase];}
  void noTarget(uint32_t now) {autoHunting=false;due=now+random(5000,9000);}
  DemoAction tick(uint32_t now,bool blocked=false) {
    if(blocked) return DemoAction::NONE;
    if(mode==DemoMode::MANUAL) return DemoAction::NONE;
    if(int32_t(now-due)<0) return DemoAction::NONE;
    if(mode==DemoMode::AUTO) {
      autoHunting=!autoHunting;
      due=now+(autoHunting?random(10000,18000):random(20000,40000));
      return autoHunting?DemoAction::AUTO_HUNT:DemoAction::RADAR;
    }
    DemoAction action=next();phase=(phase+1)%(sizeof(ACTOR_PLAN)/sizeof(ACTOR_PLAN[0]));
    uint32_t dwell=action==DemoAction::HUNT?random(10000,14000):random(4000,7000);
    due=now+dwell;return action;
  }
};

enum class TapEvent { NONE, TAPPED, CANCELLED };
struct LogoTap {
  bool active=false,suppressed=false;
  uint32_t lastInside=0;
  TapEvent update(bool down,bool inside,uint32_t now) {
    if(down && inside && !suppressed) {
      active=true;
      lastInside=now;
    } else if(down) {
      bool wasActive=active;active=false;suppressed=true;
      return wasActive?TapEvent::CANCELLED:TapEvent::NONE;
    } else if(!active || uint32_t(now-lastInside)>100) {
      bool tapped=active;
      active=false;suppressed=false;
      if(tapped) return TapEvent::TAPPED;
    }
    return TapEvent::NONE;
  }
};
