/*
  Native MT7697N station lifecycle for Tasmota.
  SPDX-License-Identifier: GPL-3.0-or-later
*/
#ifdef TASMOTA_PLATFORM_MT7697N
#include <platform/network.h>
#include <utility/wl_definitions.h>
#include <platform/sdk_network.h>
#include <platform/outage_record.h>
#include <platform/watchdog.h>

// Outage policy in seconds. Station attempts continue throughout.
const uint32_t NATIVE_WIFI_AP_DELAY = 180;         // Setup AP, only if this boot was never online
const uint32_t NATIVE_WIFI_RESTART_DARK = 600;     // Last resort while the lamp is off
const uint32_t NATIVE_WIFI_RESTART_LIT = 900;      // Last resort while the lamp is on
const uint32_t NATIVE_WIFI_PROBE = 20;             // Ask the radio processor this often while offline
const uint32_t NATIVE_WIFI_RESTART_DEAD = 60;      // It does not answer, after having been online
const uint32_t NATIVE_WIFI_RESTART_DEAD_BOOT = 300;  // Same, but never online since boot

struct {
  uint32_t since = 0;            // UpTime() when last online, or boot
  bool was_online = false;       // Credentials are known to work
  bool ap_tried = false;
  bool ap_active = false;        // The setup AP was opened automatically
  uint32_t probed = 0;           // Outage second of the last probe
  uint32_t unanswered = 0;       // Consecutive unanswered probes
  bool connect_pending = false;  // Connect once a failed station stop recovers
  mt7697::OutageRecord last;     // Last outage that ended without a restart
} NativeWifiOutage;

void WifiSetState(uint8_t state) {
  if (state == TasmotaGlobal.global_state.wifi_down) {
    if (state) {
      TasmotaGlobal.rules_flag.wifi_connected = 1;
      Wifi.link_count++;
      Wifi.downtime += UpTime() - Wifi.last_event;
    } else {
      TasmotaGlobal.rules_flag.wifi_disconnected = 1;
      Wifi.last_event = UpTime();
    }
  }
  TasmotaGlobal.global_state.wifi_down = state ^ 1;
  // This target currently exposes only its station network interface.
  TasmotaGlobal.global_state.network_down = state ^ 1;
}

void WifiShutdown(bool option) {
#ifdef USE_WEBSERVER
  NativeWifiManagerStop();
#endif
  // The ESP "erase SDK credentials" option is inapplicable: Tasmota owns them.
  (void)option;
  if (!mt7697::station().stop()) {
    AddLog(LOG_LEVEL_ERROR, PSTR("WIF: Native radio stop failed"));
  }
  Wifi.status = WL_DISCONNECTED;
  WifiSetState(0);  // Faulted or disabled networking cannot service MQTT.
}

void WifiDisable(void) {
  NativeWifiOutage.connect_pending = false;
  NativeWifiOutage.ap_active = false;
  NativeWifiOutage.since = UpTime();
  NativeWifiOutage.probed = 0;  // Counts from since
  WifiShutdown(false);
}

void WifiConnect(void) {
  WifiShutdown(false);
  if (!Settings->flag4.network_wifi) { return; }
  NativeWifiOutage.connect_pending = mt7697::station().state() == mt7697::NetworkState::Fault;
  if (NativeWifiOutage.connect_pending) { return; }
  if (Settings->sta_active >= MAX_SSIDS) {
    AddLog(LOG_LEVEL_ERROR, PSTR("WIF: Native station requires a valid SSID slot"));
    return;
  }
  const char* ssid = SettingsText(SET_STASSID1 + Settings->sta_active);
  const char* password = SettingsText(SET_STAPWD1 + Settings->sta_active);
  if (SettingsText(SET_APBSSID1 + Settings->sta_active)[0]) {
    AddLog(LOG_LEVEL_ERROR, PSTR("WIF: BSSID pinning is not implemented on MT7697N"));
    return;
  }
  if (!ssid[0]) {
#ifdef USE_WEBSERVER
    WifiManagerBegin(false);
#else
    AddLog(LOG_LEVEL_INFO, PSTR("WIF: Configure SSID and password through the serial commands"));
#endif
    return;
  }
#ifdef USE_WEBSERVER
  NativeWifiRegisterFailureHandler();
#endif
  const mt7697::StaticIp address{Settings->ipv4_address[0], Settings->ipv4_address[1],
      Settings->ipv4_address[2], Settings->ipv4_address[3], Settings->ipv4_address[4]};
  if (address.ip && !mt7697::static_ip_valid(address)) {
    AddLog(LOG_LEVEL_ERROR, PSTR("WIF: Static IP address, gateway or subnet not valid, using DHCP"));
  }
  mt7697::station_set_static_ip(address);
  if (!mt7697::station().begin(ssid, password, millis())) {
    AddLog(LOG_LEVEL_ERROR, PSTR("WIF: Native station start failed (%u)"),
           static_cast<unsigned>(mt7697::station().error()));
  }
}

#ifdef USE_WEBSERVER
// Called when the setup AP times out. An automatically opened AP returns to the
// saved network; one opened on request keeps Tasmota's restart (returns false).
bool NativeWifiFallbackExpired(void) {
  if (!NativeWifiOutage.ap_active) { return false; }
  NativeWifiOutage.ap_active = false;
  WifiConnect();
  return true;
}

void NativeWifiFallbackBegin(void) {
  NativeWifiOutage.ap_tried = true;
  WifiShutdown(false);
  if (mt7697::station().state() == mt7697::NetworkState::Disabled) {
    WifiManagerBegin(false);
    NativeWifiOutage.ap_active = NativeWifiManagerActive();
  }
  if (!NativeWifiOutage.ap_active) { WifiConnect(); }
}
#endif

mt7697::OutageRecord NativeWifiOutageSnapshot(uint32_t duration) {
  const auto& d = mt7697::station_diagnostics();
  mt7697::OutageRecord record;
  record.duration = duration;
  for (uint32_t i = 0; i < 4; i++) {
    record.tries[i] = mt7697::station().tries(static_cast<mt7697::RecoveryStep>(i));
  }
  record.reload_result = d.reload_result;
  record.radio_result = d.radio_result;
  record.disconnect_result = d.disconnect_result;
  record.failures = d.failures.load();
  record.failure_code = d.failure_code.load();
  record.step = static_cast<uint32_t>(mt7697::station().step());
  record.unresponsive = NativeWifiOutage.unanswered;
  return record;
}

void NativeWifiRestart(uint32_t outage, bool now) {
  AddLog(LOG_LEVEL_INFO, PSTR("WIF: Offline for %u s, restarting"), static_cast<unsigned>(outage));
  mt7697::save_outage(NativeWifiOutageSnapshot(outage));
  if (now) {
    // A restart through the scheduler was seen to block on the dead radio.
    mt7697::watchdog_restart_within(10000);
    XsnsXdrvCall(FUNC_ABOUT_TO_RESTART);
    SettingsSaveAll();
    EspRestart();
  }
  TasmotaGlobal.restart_flag = 2;
}

// True while the radio processor is considered dead. Further SDK calls could
// then block the main task for good, so nothing else is attempted.
bool NativeWifiRadioDead(void) {
  if (mt7697::station().state() == mt7697::NetworkState::Disabled ||
      mt7697::station().state() == mt7697::NetworkState::Online) { return false; }
  const uint32_t outage = UpTime() - NativeWifiOutage.since;
  if (outage >= NativeWifiOutage.probed + NATIVE_WIFI_PROBE) {
    NativeWifiOutage.probed = outage;
    if (mt7697::station_responsive()) { NativeWifiOutage.unanswered = 0; }
    else { NativeWifiOutage.unanswered++; }
  }
  if (NativeWifiOutage.unanswered < 2) { return false; }
  if (!TasmotaGlobal.restart_flag &&
      outage >= (NativeWifiOutage.was_online ? NATIVE_WIFI_RESTART_DEAD : NATIVE_WIFI_RESTART_DEAD_BOOT)) {
    NativeWifiRestart(outage, true);
  }
  return true;
}

void NativeWifiCheckOutage(bool online) {
  if (online) {
    const uint32_t finished = UpTime() - NativeWifiOutage.since;
    if (finished > 5) { NativeWifiOutage.last = NativeWifiOutageSnapshot(finished); }  // Checked about once per second
    NativeWifiOutage.since = UpTime();
    NativeWifiOutage.probed = 0;
    NativeWifiOutage.unanswered = 0;
    NativeWifiOutage.was_online = true;
    return;
  }
  const mt7697::NetworkState state = mt7697::station().state();
  if (state == mt7697::NetworkState::Disabled) { return; }  // Not configured
  const uint32_t outage = UpTime() - NativeWifiOutage.since;
#ifdef USE_WEBSERVER
  // A station that never connected may have wrong credentials.
  if (!NativeWifiOutage.was_online && !NativeWifiOutage.ap_tried &&
      outage >= NATIVE_WIFI_AP_DELAY) {
    NativeWifiFallbackBegin();
    return;
  }
#endif
  if (!TasmotaGlobal.restart_flag &&
      outage >= (TasmotaGlobal.power ? NATIVE_WIFI_RESTART_LIT : NATIVE_WIFI_RESTART_DARK)) {
    NativeWifiRestart(outage, false);
  }
}

void WifiCheckIp(void) {
#ifdef USE_WEBSERVER
  if (NativeWifiManagerActive()) {
    if (!NativeWifiOutage.ap_active) {
      NativeWifiOutage.since = UpTime();
      NativeWifiOutage.probed = 0;
    }
    WifiSetState(WifiHasIP() ? 1 : 0);
    return;
  }
#endif
  if (NativeWifiRadioDead()) { return; }
  mt7697::station().poll(millis());
  if (NativeWifiOutage.connect_pending &&
      mt7697::station().state() == mt7697::NetworkState::Disabled) {
    WifiConnect();
  }
  const bool online = mt7697::station().state() == mt7697::NetworkState::Online;
  static unsigned static_fallbacks = 0;
  if (static_fallbacks != mt7697::station_diagnostics().static_fallbacks) {
    static_fallbacks = mt7697::station_diagnostics().static_fallbacks;
    AddLog(LOG_LEVEL_ERROR, PSTR("WIF: No answer from the gateway with the static IP address, using DHCP"));
  }
  if (online && Wifi.status != WL_CONNECTED && !Settings->ipv4_address[0]) {
    // Mirror the DHCP lease like the ESP core does, for Status 5 and the info page.
    // A configured static address and its gateway stay as the user set them.
    Settings->ipv4_address[1] = (uint32_t)WiFi.gatewayIP();
    Settings->ipv4_address[2] = (uint32_t)WiFi.subnetMask();
    Settings->ipv4_address[3] = mt7697::station_dns_server(0);
    Settings->ipv4_address[4] = mt7697::station_dns_server(1);
  }
  Wifi.status = online ? WL_CONNECTED : WL_DISCONNECTED;
  WifiSetState(online ? 1 : 0);
  NativeWifiCheckOutage(online);
}

void WifiCheck(uint8_t param) {
  if (!Settings->flag4.network_wifi) {
    WifiDisable();
    return;
  }
#ifdef USE_WEBSERVER
  if (param == WIFI_MANAGER || param == WIFI_MANAGER_RESET_ONLY) {
    if (!NativeWifiManagerActive()) {
      WifiShutdown(false);
      WifiManagerBegin(param == WIFI_MANAGER_RESET_ONLY);
    }
    NativeWifiOutage.ap_active = false;  // Requested by the user
    NativeWifiManagerPoll();
    WifiCheckIp();
    return;
  }
  NativeWifiManagerPoll();
#endif
  if (param != WIFI_RESTART && param != WIFI_RETRY && param != WIFI_WAIT) {
    AddLog(LOG_LEVEL_ERROR, PSTR("WIF: Configuration mode %u is not implemented on MT7697N"), param);
  }
  WifiCheckIp();
}

void WifiEnable(void) { WifiConnect(); }
uint16_t WifiLinkCount(void) { return Wifi.link_count; }
int WifiState(void) {
#ifdef USE_WEBSERVER
  if (NativeWifiManagerActive()) return WIFI_MANAGER;
#endif
  return TasmotaGlobal.global_state.wifi_down ? -1 : WIFI_RESTART;
}
int WifiGetRssiAsQuality(int rssi) {
  return rssi <= -100 ? 0 : rssi >= -50 ? 100 : 2 * (rssi + 100);
}
#endif
