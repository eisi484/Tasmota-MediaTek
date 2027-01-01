// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#include <platform/native_remote.h>
#define TASMOTA_PLATFORM_MT7697N
#define USE_YLXD01YL_LIGHT
#define PROGMEM
#define PSTR(x) x
using std::max;
template<class T> T constrain(T x,T lo,T hi) { return std::max(lo,std::min(x,hi)); }
static size_t TestStrlcpy(char* p,const char* s,size_t n) { snprintf(p,n,"%s",s); return strlen(s); }
enum {SRC_BUTTON,LOG_LEVEL_INFO,LOG_LEVEL_ERROR,LOG_LEVEL_DEBUG,FUNC_LOOP,FUNC_COMMAND};
struct { bool lamp_night=false; } settings;
auto* Settings=&settings;
struct { int data_len=0,payload=0; } XdrvMailbox;
struct { bool fade_once_enabled=false,fade_once_value=false,speed_once_enabled=false; int speed_once_value=0; } Light;
struct { int ct=250; int getCT(){return ct;} } light_state;
uint32_t fake_now=0;
bool fake_wifi=false,fake_paired=false;
unsigned start_calls=0,pair_calls=0,pair_seconds=0,fake_state=0;
uint32_t millis() { return fake_now; }
bool wifi_ready() { return fake_wifi; }
void getCTRange(uint16_t* lo,uint16_t* hi) { *lo=154; *hi=370; }
template<class... T> void AddLog(T...) {}
template<class... T> void Response_P(T...) {}
template<class... T> void ResponseAppend_P(T...) {}
std::string answer;
void ResponseCmndChar(const char* s) { answer=s; }
bool DecodeCommand(const char*,void(*const*)()) { return false; }
std::vector<std::string> commands;
bool dimmer_faded=false;
void ExecuteCommand(char* s,int source) {
  assert(source==SRC_BUTTON); commands.push_back(s);
  if (!strncmp(s,"Dimmer",6)) dimmer_faded=Light.fade_once_enabled && Light.speed_once_enabled;
  if (!strcmp(s,"LampNight 1")) Settings->lamp_night=true;
  if (!strcmp(s,"LampNight 0")) Settings->lamp_night=false;
}
namespace mt7697 { namespace remote {
bool has_paired() { return fake_paired; }
bool start(uint32_t) { ++start_calls; fake_state=1; return true; }
void poll(uint32_t) {}
bool pair(uint32_t,unsigned s) { ++pair_calls; pair_seconds=s; return fake_state==4; }
bool forget(unsigned) { return false; }
Status status(uint32_t) { Status s{}; s.state=fake_state; return s; }
bool device(unsigned,uint16_t&,uint8_t[6]) { return false; }
bool action(uint32_t&) { return false; }
} }
// Bind the driver to the test helper without redeclaring a host libc symbol.
#define strlcpy TestStrlcpy
#include "../../../tasmota/tasmota_xdrv_driver/xdrv_150_mt7697_remote.ino"
#undef strlcpy

#ifdef MT7697_LAMP_CEILING4
#define P "Power2 "
#define D "Dimmer2 "
#else
#define P "Power "
#define D "Dimmer "
#endif
int main() {
  const std::pair<uint32_t,const char*> cases[]={{0,P "ON"},{1,P "OFF"},
    {7,P "TOGGLE"},{3,D "+"},{5,D "-"},
    {0x020003,D "100"},{0x020005,D "1"}};
  for (auto c:cases) {
    commands.clear(); NativeRemoteAction(c.first);
    assert(commands.size()==1 && commands[0]==c.second);
    assert(Light.fade_once_enabled && Light.fade_once_value &&
           Light.speed_once_enabled && Light.speed_once_value==1);
  }
  commands.clear(); NativeRemoteAction(4);
  assert(Settings->lamp_night && commands.back()=="LampNight 1");
  commands.clear(); NativeRemoteAction(2); assert(commands.empty());
  NativeRemoteAction(4); assert(!Settings->lamp_night);
  commands.clear(); Light={}; dimmer_faded=false; NativeRemoteAction(0x020004);
  assert((commands==std::vector<std::string>{"LampNight 1",D "1",P "ON"}));
  assert(dimmer_faded);  // It switches on a lamp that is off.
  Settings->lamp_night=false;
  light_state.ct=370; commands.clear(); NativeRemoteAction(2);
  assert(commands.back()=="CT 349");
  light_state.ct=154; NativeRemoteAction(2); assert(commands.back()=="CT 175");
  const auto n=commands.size(); NativeRemoteAction(6); NativeRemoteAction(0x020001);
  assert(commands.size()==n && NativeRemoteUnsupported==2); // No factory reset.
  Xdrv150(FUNC_LOOP); assert(!NativeRemoteStarted && !start_calls); // No radio init before Wi-Fi.
  fake_wifi=true; fake_now=9999; Xdrv150(FUNC_LOOP); assert(!NativeRemoteChecked);
  fake_now=10000; Xdrv150(FUNC_LOOP);
  assert(NativeRemoteChecked && !NativeRemoteStarted && !start_calls); // Nothing paired: BLE stays off.
  // RemotePair starts the receiver and opens the window once it scans.
  XdrvMailbox.data_len=2; XdrvMailbox.payload=60; CmndRemotePair();
  assert(NativeRemoteStarted && start_calls==1 && !pair_calls);
  Xdrv150(FUNC_LOOP); assert(!pair_calls);
  fake_state=4; Xdrv150(FUNC_LOOP); Xdrv150(FUNC_LOOP);
  assert(pair_calls==1 && pair_seconds==60);
  XdrvMailbox.payload=0; CmndRemotePair(); assert(pair_calls==2 && !pair_seconds && start_calls==1);
  // RemotePair 0 cancels a pairing that still waits for the receiver.
  NativeRemoteStarted=false; XdrvMailbox.payload=60; CmndRemotePair(); assert(NativeRemotePendingPair==60);
  XdrvMailbox.payload=0; CmndRemotePair(); assert(answer=="Done" && !NativeRemotePendingPair);
  CmndRemotePair(); assert(answer!="Done");  // Nothing left to cancel.
  start_calls=1;
  // A paired remote starts it automatically.
  NativeRemoteChecked=NativeRemoteStarted=false; fake_paired=true;
  Xdrv150(FUNC_LOOP); Xdrv150(FUNC_LOOP); assert(NativeRemoteStarted && start_calls==2);
  puts("Remote lamp mappings: day/night, power, brightness, CT endpoints, 500 ms and unsupported actions pass");
}
