// SPDX-License-Identifier: GPL-3.0-or-later
#include "sdk_network.h"
#include "wifi_startup.h"
#include "system.h"
#include "watchdog.h"
#include "silence_watch.h"
#ifdef MT7697_NETWORK_TRACE
#include "rx_trace.h"
#endif
#include <variant.h>
#include <delay.h>
#include <string.h>
extern "C" {
#include <wifi_api.h>
#include <wifi_private_api.h>
#include <ethernetif.h>
#include <lwip/netif.h>
#include <lwip/dhcp.h>
#include <lwip/tcpip.h>
#include <lwip/sys.h>
#include <lwip/dns.h>
#include <netif/etharp.h>
}

namespace mt7697 {
namespace {
SdkNetworkDriver station_driver;
Network station_network(station_driver);
bool started = false;
bool ip_ready_notified = false;
std::atomic<uint32_t> frames_received{0};
SilenceWatch silence;
bool silent = false;
// Owned by the TCP/IP task, independently of the SDK's netif link flag.
bool dhcp_running = false;
// Static address: confirmed once the gateway has answered from it.
constexpr uint32_t kStaticLimitMs = 30000;
bool static_running = false, static_confirmed = false, static_failed = false;
uint32_t static_since = 0, static_asked = 0;
StaticIp static_ip;  // Main task
StationDiagnostics diagnostics;
// Main-task requests are serialized through the TCP/IP mailbox. No Arduino
// station callbacks are registered: their AP/STA event handling is ambiguous.
struct Request { bool link; bool reset; bool online; bool ok; bool probe; sys_sem_t done;
  StaticIp address; uint32_t now; bool fallback;
#ifdef MT7697_NETWORK_TRACE
  unsigned dhcp_state; unsigned dhcp_tries;
#endif
};
// DHCP only replaces the servers it offers, so the old ones must go with the old address.
void clear_address(netif* sta) {
  netif_set_addr(sta, IP4_ADDR_ANY, IP4_ADDR_ANY, IP4_ADDR_ANY);
  dns_setserver(0, IP4_ADDR_ANY);
  dns_setserver(1, IP4_ADDR_ANY);
}
void update_static(netif* sta, Request& request) {
  if (!static_running) {
    if (dhcp_running) dhcp_stop(sta);
    dhcp_running = false;
    ip_addr_t ip{}, mask{}, gateway{}, dns1{}, dns2{};
    ip.addr = request.address.ip;
    mask.addr = request.address.mask;
    gateway.addr = request.address.gateway;
    dns1.addr = request.address.dns1;
    dns2.addr = request.address.dns2;
    netif_set_addr(sta, &ip, &mask, &gateway);
    dns_setserver(0, &dns1);
    dns_setserver(1, &dns2);
    netif_set_up(sta);
    netif_set_link_up(sta);
    static_running = true;
    static_confirmed = false;
    static_since = static_asked = request.now;
    etharp_cleanup_netif(sta);  // An answer from an earlier association proves nothing
    etharp_request(sta, &sta->gw);
  } else if (!static_confirmed) {
    eth_addr* mac = nullptr;
    const ip_addr_t* found = nullptr;
    if (etharp_find_addr(sta, &sta->gw, &mac, &found) >= 0) {
      static_confirmed = true;
    } else if (request.now - static_since >= kStaticLimitMs) {
      static_running = false;
      static_failed = request.fallback = true;  // The next poll starts DHCP
      clear_address(sta);
    } else if (request.now - static_asked >= 1000) {
      static_asked = request.now;
      etharp_request(sta, &sta->gw);
    }
  }
}
void update_interface(void* argument) {
  auto& request = *static_cast<Request*>(argument);
  netif* sta = netif_find_by_type(NETIF_TYPE_STA);
  request.ok = sta != nullptr;
  if (sta) {
    if (request.reset || !request.link) {
      dhcp_stop(sta);
      dhcp_running = static_running = static_failed = false;
      netif_set_link_down(sta);
      clear_address(sta);
    } else if (request.address.ip && !static_failed) {
      update_static(sta, request);
    } else if (!dhcp_running) {
      netif_set_up(sta);
      netif_set_link_up(sta);
      const int result = dhcp_start(sta);
#ifdef MT7697_NETWORK_TRACE
      network_trace_printf("NET: station DHCP start result=%d\n",result);
#endif
      request.ok = result == ERR_OK;
      dhcp_running = request.ok;
      if (!request.ok) netif_set_link_down(sta);
    }
#ifdef MT7697_NETWORK_TRACE
    request.dhcp_state = sta->dhcp ? sta->dhcp->state : 0;
    request.dhcp_tries = sta->dhcp ? sta->dhcp->tries : 0;
#endif
    request.online = request.link && !request.reset && request.ok &&
        (static_running ? static_confirmed : bool(dhcp_supplied_address(sta))) && !ip4_addr_isany_val(sta->ip_addr);
    // The directly connected AP subnet retains its route; external traffic
    // uses the station only once its gateway is known.
    if (request.online) netif_set_default(sta);
    // Without a gateway there is nobody who must answer.
    request.probe = request.probe && request.online && !ip4_addr_isany_val(sta->gw);
    if (request.probe) etharp_request(sta, &sta->gw);
  }
  sys_sem_signal(&request.done);
}
bool interface_request(bool link, bool reset, bool* online = nullptr, bool* probe = nullptr) {
  Request request{};
  request.link=link;request.reset=reset;request.probe=probe && *probe;
  request.address=static_ip;request.now=millis();
  if (sys_sem_new(&request.done, 0) != ERR_OK) return false;
  if (tcpip_callback(update_interface, &request) != ERR_OK) {
    sys_sem_free(&request.done);
    return false;
  }
  sys_arch_sem_wait(&request.done, 0);
  sys_sem_free(&request.done);
#ifdef MT7697_NETWORK_TRACE
  static unsigned last_state = ~0u, last_tries = ~0u;
  if (request.dhcp_state != last_state || request.dhcp_tries != last_tries) {
    network_trace_printf("NET: station link=%u DHCP state=%u tries=%u lease=%u\n",
        unsigned(link),request.dhcp_state,request.dhcp_tries,unsigned(request.online));
    last_state=request.dhcp_state;last_tries=request.dhcp_tries;
    report_network_rx();
    if (link) {
      uint8_t bssid[6],channel;
      uint32_t filter;
      const int br=wifi_config_get_bssid(bssid);
      const int cr=wifi_config_get_channel(WIFI_PORT_STA,&channel);
      const int fr=wifi_config_get_rx_filter(&filter);
      if (br>=0 && cr>=0 && fr>=0)
        network_trace_printf("NET: BSSID=%02X:%02X:%02X:%02X:%02X:%02X channel=%u RX filter=%08lX\n",
            bssid[0],bssid[1],bssid[2],bssid[3],bssid[4],bssid[5],channel,
            static_cast<unsigned long>(filter));
      else network_trace_printf("NET: radio diagnostic errors bssid=%d channel=%d filter=%d\n",br,cr,fr);
    }
  }
#endif
  if (request.fallback) ++diagnostics.static_fallbacks;
  if (online) *online = request.online;
  if (probe) *probe = request.probe;
  return request.ok;
}
}
Network& station() { return station_network; }

namespace {
// Without an association there is nothing to disconnect, and the radio may
// reject the request. Only an association that remains is a failure; otherwise
// every retry after a lost link would abort here.
bool disconnect_station() {
  const int result = wifi_connection_disconnect_ap();
  if (result >= 0) return true;
  diagnostics.disconnect_result = result;
  uint8_t link = 0;
  if (wifi_connection_get_link_status(&link) < 0 || link == WIFI_STATUS_LINK_CONNECTED) return false;
  ++diagnostics.idle_disconnects;
  return true;
}
bool configure_station(const char* ssid, const char* password) {
  const bool secured = password[0] != '\0';
  return !(wifi_config_set_ssid(WIFI_PORT_STA,
          reinterpret_cast<uint8_t*>(const_cast<char*>(ssid)), strlen(ssid)) < 0 ||
      wifi_config_set_security_mode(WIFI_PORT_STA,
          secured ? WIFI_AUTH_MODE_WPA2_PSK : WIFI_AUTH_MODE_OPEN,
          secured ? WIFI_ENCRYPT_TYPE_AES_ENABLED : WIFI_ENCRYPT_TYPE_WEP_DISABLED) < 0 ||
      (secured && wifi_config_set_wpa_psk_key(WIFI_PORT_STA,
          reinterpret_cast<uint8_t*>(const_cast<char*>(password)), strlen(password)) < 0));
}
bool start_failed(const char* step) {
  ++diagnostics.start_failures;
  diagnostics.failed_step = step;
  return false;
}
}
const StationDiagnostics& station_diagnostics() { return diagnostics; }

void radio_begin() {
  if (wifi_ready()) return;
  // After a watchdog restart only the regular limit applies, so that a radio
  // that stays unavailable cannot cause rapid restarts.
  const bool limited = reset_reason() != ResetReason::Watchdog;
  const uint32_t begin = millis();
  if (limited) watchdog_restart_within(15000);
  init_global_connsys();
  if (limited) watchdog_restart_cancel();
  diagnostics.init_ms = millis() - begin;
}
void station_set_static_ip(const StaticIp& config) {
  static_ip = static_ip_valid(config) ? config : StaticIp{};
}
bool station_start(const char* ssid, const char* password) {
  ++diagnostics.starts;
  const bool initialized = wifi_ready();
  started = false;
  ip_ready_notified = false;
  radio_begin();
  // The Arduino BSP initializes this to STATIC. That makes the supplicant
  // release radio acquisition privilege before DHCP has received its offer.
  // Keep the driver in DHCP mode and signal IP-ready only after a bound lease
  // or a confirmed static address.
  if (wifi_config_set_ip_mode(STA_IP_MODE_DHCP) < 0) return start_failed("ip-mode");
  uint8_t mode = WIFI_MODE_STA_ONLY;
  if (wifi_config_get_opmode(&mode) < 0) return start_failed("mode");
  // Preserve the setup AP while explicitly testing new station credentials.
  // Outside a trial the manager uses AP-only, with no station scan retries.
  if (mode == WIFI_MODE_AP_ONLY &&
      (wifi_config_set_opmode(WIFI_MODE_REPEATER) < 0 ||
       !apply_setup_ap())) return start_failed("setup-ap");
  // Disconnect the station without cycling the shared radio. In this SDK the
  // disconnect implementation explicitly handles modes 1 and 3; set_radio
  // rejects mode 3. A fresh initialization has no association to disconnect.
  if (initialized && !disconnect_station()) return start_failed("disconnect");
  if (!interface_request(false, true)) return start_failed("interface");
  if (!configure_station(ssid, password)) return start_failed("credentials");
  if (wifi_config_reload_setting() < 0) return start_failed("reload");
  started = true;
  return true;
}
bool station_recover(RecoveryStep step, const char* ssid, const char* password) {
  uint8_t mode = WIFI_MODE_STA_ONLY;
  // The radio is shared with a setup AP; only a lone station may cycle it.
  if (!wifi_ready() || wifi_config_get_opmode(&mode) < 0 || mode != WIFI_MODE_STA_ONLY) return false;
  if (step == RecoveryStep::Radio) {
    diagnostics.radio_result = wifi_config_set_radio(0);
    delay(200);
    const int on = wifi_config_set_radio(1);
    if (on < 0) diagnostics.radio_result = on;
    if (!configure_station(ssid, password)) return start_failed("credentials");
  }
  diagnostics.reload_result = wifi_config_reload_setting();
  started = true;
  return diagnostics.reload_result >= 0;
}
void station_frame_received() { frames_received.fetch_add(1); }
void station_failure_event(uint32_t code) {
  diagnostics.failure_code.store(code);
  diagnostics.failures.fetch_add(1);
}
bool station_stop() {
  started = false;
  ip_ready_notified = false;
  if (!wifi_ready()) return true;
  ++diagnostics.stops;
  uint8_t mode = WIFI_MODE_STA_ONLY;
  const bool disconnected = wifi_config_get_opmode(&mode) >= 0 &&
      (mode == WIFI_MODE_AP_ONLY || disconnect_station());
  const bool stopped = interface_request(false, true) && disconnected;
  if (!stopped) ++diagnostics.stop_failures;
  return stopped;
}
bool station_online() {
  if (!started) return false;
  uint8_t link = 0;
  const bool connected = wifi_connection_get_link_status(&link) >= 0 &&
      link == WIFI_STATUS_LINK_CONNECTED;
  bool online = false;
  const uint32_t now = millis();
  bool probe = ip_ready_notified && silence.poll(now, frames_received.load());
  if (!interface_request(connected, false, &online, &probe) || !online) {
    ip_ready_notified = false;
    silent = false;
    return false;
  }
  if (!ip_ready_notified) {
    const int result = wifi_connection_inform_ip_ready();
#ifdef MT7697_NETWORK_TRACE
    network_trace_printf("NET: station lease bound, radio IP-ready result=%d\n",result);
#endif
    if (result < 0) return false;
    ip_ready_notified = true;
    silence.reset(now, frames_received.load());
  }
  if (probe) silence.probed(now);
  // Offline for the caller, whose recovery then asks the radio and escalates. The
  // interface stays up: one received frame ends the silence.
  const bool was_silent = silent;
  silent = silence.silent(now);
  if (silent && !was_silent) ++diagnostics.silences;
  return !silent;
}
bool station_responsive() {
  uint8_t mode = 0;
  return !wifi_ready() || wifi_config_get_opmode(&mode) >= 0;
}
uint32_t station_dns_server(uint8_t index) {
  if (index >= DNS_MAX_SERVERS) return 0;
  const ip_addr_t server = dns_getserver(index);
  return ip_addr_get_ip4_u32(&server);
}
bool SdkNetworkDriver::start(const char* ssid, const char* password) {
  return station_start(ssid, password);
}
bool SdkNetworkDriver::recover(RecoveryStep step, const char* ssid, const char* password) {
  return station_recover(step, ssid, password);
}
bool SdkNetworkDriver::stop() { return station_stop(); }
bool SdkNetworkDriver::online() { return station_online(); }
}
