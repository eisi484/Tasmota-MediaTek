// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>
#include <cassert>
#include <cstdio>
#include <string>
#define PROGMEM
#define PSTR(x) x
#define TASMOTA_PLATFORM_MT7697N
#define USE_WEBSERVER
#include "include/tasmota.h"
#include "language/en_GB.h"
#include "include/tasmota_template.h"
#include "include/tasmota_types.h"
#include "../platform/sdk_network.h"
#include "../platform/outage_record.h"

extern "C" volatile uint32_t mt7697_outage_record[16];
TSettings settings{};
TSettings* Settings = &settings;
struct {
  struct { bool wifi_down = true, network_down = true; } global_state;
  struct { bool wifi_connected = false, wifi_disconnected = false; } rules_flag;
  uint32_t power = 0;
  uint8_t restart_flag = 0;
} TasmotaGlobal;
struct { uint16_t link_count = 0; uint32_t downtime = 0, last_event = 0; uint8_t status = 0; } Wifi;
uint32_t now = 0;
int errors = 0;
bool configured = true, bssid_set = false;
void AddLog(int level, const char*, ...) { if (level == LOG_LEVEL_ERROR) { ++errors; } }
uint32_t millis() { return now; }
uint32_t UpTime() { return now / 1000; }
const char* SettingsText(uint32_t index) {
  if (index == SET_STASSID1) { return configured ? "lamp-network" : ""; }
  if (index == SET_STAPWD1) { return "password"; }
  if (index == SET_APBSSID1) { return bssid_set ? "00:11:22:33:44:55" : ""; }
  return "";
}
struct Driver : mt7697::NetworkDriver {
  bool connected = false, stops_ok = true;
  int starts = 0;
  bool start(const char*, const char*) override { ++starts; return true; }
  bool stop() override { connected = false; return stops_ok; }
  bool online() override { return connected; }
  bool recover(mt7697::RecoveryStep, const char*, const char*) override { ++recoveries; return true; }
  int recoveries = 0;
} driver;
namespace mt7697 {
Network native_network(driver);
Network& station() { return native_network; }
StationDiagnostics station_counters;
const StationDiagnostics& station_diagnostics() { return station_counters; }
StaticIp static_used;
void station_set_static_ip(const StaticIp& config) { static_used = config; }
}

bool manager_active=false;
unsigned manager_starts=0;
void NativeWifiManagerStop() {manager_active=false;}
bool NativeWifiManagerActive() {return manager_active;}
void NativeWifiManagerPoll() {}
bool NativeWifiRegisterFailureHandler() {return true;}
bool manager_fails=false;
void WifiManagerBegin(bool) {manager_active=!manager_fails;++manager_starts;}
bool WifiHasIP() {return driver.connected;}
struct {
  uint32_t gateway = 0x01B2A8C0, mask = 0x00FFFFFF;
  uint32_t gatewayIP() { return gateway; }
  uint32_t subnetMask() { return mask; }
} WiFi;
uint32_t dns_servers[2] = {0x01B2A8C0, 0};
namespace mt7697 { uint32_t station_dns_server(uint8_t index) { return dns_servers[index]; } }
bool radio_answers = true;
int direct_restarts = 0;
std::string restart_order;
bool XsnsXdrvCall(uint32_t function) { assert(function == FUNC_ABOUT_TO_RESTART); restart_order += 'a'; return true; }
void SettingsSaveAll() { restart_order += 's'; }
void EspRestart() { restart_order += 'r'; ++direct_restarts; }
namespace mt7697 { void watchdog_restart_within(uint32_t ms) { assert(ms == 10000); restart_order += 'w'; } }
int probes = 0;
namespace mt7697 { bool station_responsive() { ++probes; return radio_answers; } }
#include "tasmota_support/support_wifi_mt7697.ino"

int main() {
  WifiConnect();
  assert(driver.starts == 0);  // Disabled setting is respected.
  Settings->flag4.network_wifi = true;
  configured = false;
  WifiConnect();
  assert(driver.starts == 0);
  assert(manager_active && manager_starts==1 && WifiState()==WIFI_MANAGER);
  configured = true;
  Settings->sta_active = MAX_SSIDS;
  WifiConnect();
  assert(driver.starts == 0 && errors == 1);
  Settings->sta_active = 0;
  bssid_set = true;
  WifiConnect();
  assert(driver.starts == 0 && errors == 2);
  bssid_set = false;
  WifiConnect();
  assert(driver.starts == 1 && WifiState() == -1);
  now = 5000;
  driver.connected = true;
  WifiCheck(WIFI_RESTART);
  assert(WifiState() == WIFI_RESTART && Wifi.status == WL_CONNECTED);
  assert(!TasmotaGlobal.global_state.network_down && Wifi.link_count == 1 && Wifi.downtime == 5);
  assert(TasmotaGlobal.rules_flag.wifi_connected);
  // The DHCP lease is mirrored into the settings shown by Status 5.
  assert(Settings->ipv4_address[0] == 0);
  assert(Settings->ipv4_address[1] == 0x01B2A8C0 && Settings->ipv4_address[2] == 0x00FFFFFF);
  assert(Settings->ipv4_address[3] == 0x01B2A8C0 && Settings->ipv4_address[4] == 0);
  WiFi.gateway = 0xFEB2A8C0;
  WifiCheck(WIFI_RESTART);
  assert(Settings->ipv4_address[1] == 0x01B2A8C0);  // Only refreshed on (re)connect.
  assert(Wifi.link_count == 1);  // No repeated connection event.
  now = 6000;
  driver.connected = false;
  WifiCheck(WIFI_RESTART);
  assert(TasmotaGlobal.global_state.network_down && TasmotaGlobal.rules_flag.wifi_disconnected);
  now = 11000;
  WifiCheck(WIFI_RESTART);
  assert(driver.starts == 1);  // The SDK reconnects undisturbed at first.
  now = 12000;
  driver.connected = true;
  WifiCheck(WIFI_RESTART);
  assert(WifiLinkCount() == 2 && Wifi.downtime == 11);
  assert(Settings->ipv4_address[1] == 0xFEB2A8C0);  // New lease after reconnect.
  const int prior_errors=errors;
  WifiCheck(WIFI_MANAGER);
  assert(manager_active && manager_starts==2 && errors==prior_errors);
  WifiCheck(WIFI_MANAGER);
  assert(manager_starts==2);
  Settings->flag4.network_wifi = false;
  WifiCheck(WIFI_RESTART);
  assert(mt7697::station().state() == mt7697::NetworkState::Disabled);
  assert(TasmotaGlobal.global_state.network_down);
  Settings->flag4.network_wifi = true;
  WifiEnable();
  // Known-good credentials: an outage only retries, without setup AP or restart.
  const auto run=[](uint32_t seconds) {
    while (seconds--) { now+=1000; WifiCheck(WIFI_RESTART); }
  };
  unsigned managers=manager_starts;
  int starts=driver.starts;
  TasmotaGlobal.power=1;
  run(800);
  assert(manager_starts==managers && !TasmotaGlobal.restart_flag && driver.recoveries>=6 && driver.starts>starts);
  driver.connected=true;
  run(90);
  assert(WifiState()==WIFI_RESTART);
  assert(NativeWifiOutage.last.duration>=800 && NativeWifiOutage.last.duration<=900 &&
         NativeWifiOutage.last.tries[1]>=3);
  // Last resort: 15 minutes while lit, 10 minutes while dark.
  driver.connected=false;
  run(890);
  assert(!TasmotaGlobal.restart_flag);
  run(20);
  assert(TasmotaGlobal.restart_flag==2 && manager_starts==managers);
  // The result survives the restart; corruption or power loss discards it.
  mt7697::OutageRecord saved;
  assert(mt7697::load_outage(saved) && saved.duration>=900 && saved.tries[1]>=3 && saved.tries[2]>=3);
  mt7697_outage_record[2]^=1;assert(!mt7697::load_outage(saved));mt7697_outage_record[2]^=1;
  assert(mt7697::load_outage(saved));
  for (auto& word : mt7697_outage_record) word=0;
  assert(!mt7697::load_outage(saved));
  TasmotaGlobal.restart_flag=0;TasmotaGlobal.power=0;
  driver.connected=true;run(90);driver.connected=false;
  run(590);
  assert(!TasmotaGlobal.restart_flag);
  run(20);
  assert(TasmotaGlobal.restart_flag==2 && manager_starts==managers);
  TasmotaGlobal.restart_flag=0;
  // The radio processor stops answering: restart quickly and call nothing else.
  TasmotaGlobal.power=1;
  driver.connected=true;run(90);
  assert(WifiState()==WIFI_RESTART);
  assert(!direct_restarts);  // Ordinary outages restart through the scheduler.
  probes=0;radio_answers=false;driver.connected=false;
  const int dead_recoveries=driver.recoveries;
  run(58);
  assert(!TasmotaGlobal.restart_flag && probes==2);
  run(5);
  assert(direct_restarts==1 && restart_order=="wasr" && driver.recoveries==dead_recoveries && probes<=3);
  assert(mt7697::load_outage(saved) && saved.unresponsive>=2 && saved.duration<=64);
  // One missed answer is not enough, and a recovered radio resets the count.
  radio_answers=true;driver.connected=true;run(25);TasmotaGlobal.restart_flag=0;
  driver.connected=false;radio_answers=false;run(25);radio_answers=true;run(20);radio_answers=false;run(18);
  assert(!TasmotaGlobal.restart_flag && NativeWifiOutage.unanswered<2);
  radio_answers=true;driver.connected=true;run(90);
  // Wi-Fi switched off and on, or a setup AP, during an outage must not delay the next probe.
  driver.connected=false;run(200);assert(NativeWifiOutage.probed>=180);
  WifiDisable();WifiEnable();probes=0;run(25);assert(probes==1);
  run(200);manager_active=true;run(5);manager_active=false;probes=0;run(25);assert(probes==1);
  driver.connected=true;run(90);
  // Never online since boot: wait longer, and do not open the setup AP on a dead radio.
  driver.connected=false;radio_answers=false;
  NativeWifiOutage={};NativeWifiOutage.since=UpTime();
  run(290);
  assert(!TasmotaGlobal.restart_flag && manager_starts==managers);
  run(20);
  assert(TasmotaGlobal.restart_flag==2 && manager_starts==managers);
  radio_answers=true;driver.connected=true;run(90);TasmotaGlobal.restart_flag=0;driver.connected=false;run(1);
  // Never online since boot: the setup AP opens once, then the station resumes.
  TasmotaGlobal.power=1;
  NativeWifiOutage={};NativeWifiOutage.since=UpTime();
  run(175);
  assert(!manager_active);
  run(90);
  assert(manager_active && manager_starts==managers+1);
  assert(mt7697::station().state()==mt7697::NetworkState::Disabled);
  starts=driver.starts;
  assert(NativeWifiFallbackExpired());
  assert(!manager_active && driver.starts==starts+1 && !TasmotaGlobal.restart_flag);
  run(500);
  assert(manager_starts==managers+1 && !TasmotaGlobal.restart_flag);
  driver.connected=true;run(90);
  assert(WifiState()==WIFI_RESTART);
  // If the setup AP fails to start, the station continues.
  driver.connected=false;manager_fails=true;
  NativeWifiOutage={};NativeWifiOutage.since=UpTime();
  run(300);
  assert(!manager_active && manager_starts==managers+2);
  assert(mt7697::station().state()!=mt7697::NetworkState::Disabled);
  manager_fails=false;
  // A setup AP opened by the user keeps the restart on timeout.
  WifiCheck(WIFI_MANAGER);
  assert(manager_active && !NativeWifiFallbackExpired());
  run(2000);
  assert(!TasmotaGlobal.restart_flag);
  // A failed stop while reconnecting recovers by itself.
  driver.stops_ok=false;
  WifiConnect();
  manager_active=false;
  driver.stops_ok=true;
  run(90);
  assert(mt7697::station().state()!=mt7697::NetworkState::Fault);
  WifiConnect();
  driver.stops_ok=false;
  WifiConnect();
  assert(mt7697::station().state()==mt7697::NetworkState::Fault);
  run(70);
  assert(mt7697::station().state()==mt7697::NetworkState::Fault);
  driver.stops_ok=true;
  starts=driver.starts;
  run(90);
  assert(driver.starts>starts && mt7697::station().state()!=mt7697::NetworkState::Fault);
  driver.stops_ok = false;
  WifiDisable();
  assert(mt7697::station().state() == mt7697::NetworkState::Fault);
  assert(WifiState() == -1);
  assert(WifiGetRssiAsQuality(-101) == 0 && WifiGetRssiAsQuality(-75) == 50);
  // A static address is passed on and never overwritten; an invalid one is reported.
  driver.stops_ok = true;
  driver.connected = false;
  run(90);
  const uint32_t fixed[5] = {0x3200A8C0, 0x0100A8C0, 0x00FFFFFF, 0x0100A8C0, 0};
  for (unsigned i = 0; i < 5; ++i) { Settings->ipv4_address[i] = fixed[i]; }
  errors = 0;
  starts = driver.starts;
  Settings->flag4.network_wifi = true;
  WifiConnect();
  assert(driver.starts == starts + 1 && !errors);
  assert(mt7697::static_used.ip == fixed[0] && mt7697::static_used.gateway == fixed[1] &&
         mt7697::static_used.mask == fixed[2] && mt7697::static_used.dns1 == fixed[3] && !mt7697::static_used.dns2);
  mt7697::station_counters.static_fallbacks = 1;
  driver.connected = true;
  WiFi.gateway = 0x0102A8C0;
  run(2);
  assert(WifiState() == WIFI_RESTART && errors == 1);  // Reported once
  for (unsigned i = 0; i < 5; ++i) { assert(Settings->ipv4_address[i] == fixed[i]); }
  Settings->ipv4_address[1] = 0;
  WifiConnect();
  assert(driver.starts == starts + 2 && errors == 2);
  puts("Core network tests passed: native lifecycle, Tasmota flags/events, downtime, DHCP lease mirror, outage policy, unsupported settings and stop failure.");
}
