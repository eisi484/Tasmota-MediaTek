// SPDX-License-Identifier: GPL-3.0-or-later
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "../platform/sdk_network.h"
#include "../platform/system.h"
#include "../platform/watchdog.h"
#include <LWiFi.h>
static netif iface{};
static bool initialized=false, tcpip=false, missing=false;
static int fail_call=0, calls=0, dhcp_calls=0, dhcp_error=0, mailbox_error=0;
static uint8_t link_status=0;
static uint8_t radio_mode=WIFI_MODE_STA_ONLY;
static bool mode_query_error=false;
static int driver_ip_mode=0,ready_calls=0,ready_result=0;
static std::string sequence;
static bool gateway_known=false;
static uint32_t dns_set[2]={};
static int operation(char code) { sequence+=code; return ++calls==fail_call ? -1 : 0; }
namespace mt7697 { bool apply_setup_ap() {
  assert(radio_mode==WIFI_MODE_REPEATER);return operation('P')>=0;
}
void report_network_rx() {}
void network_trace_printf(const char*, ...) {}
}
static unsigned delayed=0;
void delay(uint32_t ms) {delayed=ms;}
extern "C" {
const ip_addr_t zero_ip{};
ip_addr_t dns_getserver(uint8_t numdns) { return ip_addr_t{numdns == 0 ? 0x01B2A8C0u : 0u}; }
uint32_t clock_ms=100;
int limits=0,cancels=0;
mt7697::ResetReason reason=mt7697::ResetReason::Software;
void init_global_connsys() { initialized=true;clock_ms+=2500; }
bool wifi_ready() { return initialized; }
int wifi_config_set_ip_mode(uint8_t mode) {
  assert(mode==STA_IP_MODE_DHCP);
  int result=operation('I');if(result==0)driver_ip_mode=mode;return result;
}
int wifi_config_get_bssid(uint8_t* mac) {memset(mac,0,6);return 0;}
int wifi_config_get_channel(uint8_t,uint8_t* channel) {*channel=1;return 0;}
int wifi_config_get_rx_filter(uint32_t* filter) {*filter=0;return 0;}
int wifi_connection_inform_ip_ready() {
  assert(!tcpip && driver_ip_mode==STA_IP_MODE_DHCP);
  assert((iface.lease || gateway_known) && iface.ip_addr.addr);
  ++ready_calls;return ready_result;
}
int wifi_config_get_opmode(uint8_t* mode) {*mode=radio_mode;return mode_query_error?-1:0;}
int wifi_config_set_opmode(uint8_t mode) {
  int result=operation('M');if(result==0)radio_mode=mode;return result;
}
int wifi_config_set_radio(uint8_t on) {
  assert(radio_mode==WIFI_MODE_STA_ONLY && "Shared radio must not be toggled");
  return operation(on?'1':'0');
}
int wifi_connection_disconnect_ap() {int result=operation('D');if (result==0)link_status=0;return result;}
int wifi_config_set_ssid(uint8_t port,uint8_t*,uint8_t) { assert(port==0);return operation('S'); }
int wifi_config_set_security_mode(uint8_t port,int auth,int encryption) {
  assert(port==0);assert((auth==WIFI_AUTH_MODE_WPA2_PSK && encryption==WIFI_ENCRYPT_TYPE_AES_ENABLED)||
      (auth==WIFI_AUTH_MODE_OPEN && encryption==WIFI_ENCRYPT_TYPE_WEP_DISABLED));return operation('A');
}
int wifi_config_set_wpa_psk_key(uint8_t,uint8_t*,uint8_t) {return operation('K');}
int wifi_config_reload_setting() {assert(driver_ip_mode==STA_IP_MODE_DHCP);return operation('R');}
int wifi_connection_get_link_status(uint8_t* value) {*value=link_status;return 0;}
netif* netif_find_by_type(int) {assert(tcpip);return missing?nullptr:&iface;}
void netif_set_link_down(netif* n) {assert(tcpip);n->link=false;}
void netif_set_link_up(netif* n) {assert(tcpip);n->link=true;}
void netif_set_up(netif* n) {assert(tcpip);n->up=true;}
void netif_set_default(netif*) {assert(tcpip);}
void netif_set_addr(netif* n,const ip_addr_t* ip,const ip_addr_t*,const ip_addr_t* gw) {assert(tcpip);n->ip_addr=*ip;if(gw->addr)n->gw=*gw;}
void dns_setserver(uint8_t i,const ip_addr_t* server) {assert(tcpip);dns_set[i]=server->addr;}
int netif_is_link_up(netif* n) {assert(tcpip);return n->link;}
static int arp_calls=0,arp_error=0;
int etharp_request(netif* n,const ip_addr_t* ip) {assert(tcpip && ip==&n->gw);++arp_calls;return arp_error;}
signed char etharp_find_addr(netif* n,const ip_addr_t* ip,eth_addr**,const ip_addr_t**) {assert(tcpip && ip==&n->gw);return gateway_known?0:-1;}
void etharp_cleanup_netif(netif*) {assert(tcpip);gateway_known=false;}
int dhcp_start(netif*) {assert(tcpip);++dhcp_calls;return dhcp_error;}
void dhcp_stop(netif* n) {assert(tcpip);n->lease=false;}
int dhcp_supplied_address(netif* n) {assert(tcpip);return n->lease;}
int sys_sem_new(sys_sem_t* s,int) {*s=0;return 0;}
void sys_sem_free(sys_sem_t*) {}
void sys_sem_signal(sys_sem_t* s) {*s=1;}
void sys_arch_sem_wait(sys_sem_t* s,int) {assert(*s==1);}
int tcpip_callback(void(*f)(void*),void* p) {
  if(mailbox_error)return -1;
  tcpip=true;f(p);tcpip=false;return 0;
}
}
uint32_t millis() {return clock_ms;}
namespace mt7697 {
ResetReason reset_reason() {return reason;}
void watchdog_restart_within(uint32_t ms) {assert(ms==15000 && !initialized);++limits;}
void watchdog_restart_cancel() {assert(initialized);++cancels;}
}
int main() {
  using namespace mt7697;
  assert(station_stop()); // no radio call before initialization
  assert(sequence.empty());
  assert(station_start("router","password"));assert(sequence=="ISAKR");
  // Only the first radio start is limited, and never after a watchdog restart.
  assert(limits==1 && cancels==1 && station_diagnostics().init_ms==2500);
  radio_begin();assert(limits==1);
  initialized=false;reason=ResetReason::Watchdog;radio_begin();
  assert(initialized && limits==1 && cancels==1);
  assert(!station_online() && dhcp_calls==0);
  assert(ready_calls==0);
  link_status=1;assert(!station_online() && dhcp_calls==1);
  assert(!station_online() && dhcp_calls==1); // no DHCP restart per poll
  assert(ready_calls==0); // association/discovery is not IP-ready
  iface.ip_addr.addr=123;iface.lease=true;assert(station_online());
  assert(ready_calls==1);assert(station_online() && ready_calls==1);
  // New credentials never inherit a previous lease, even for the same SSID.
  assert(station_start("router","wrong-pass"));assert(!station_online());
  assert(iface.ip_addr.addr==0 && !iface.lease);
  link_status=1;assert(!station_online());iface.ip_addr.addr=456;iface.lease=true;
  assert(station_online());link_status=0;assert(!station_online());
  assert(iface.ip_addr.addr==0 && !iface.link);
  sequence.clear();assert(station_start("open",""));assert(sequence=="IDSAR");
  assert(station_stop());assert(!station_online());
  // Every configuration error blocks success and can be cleaned up.
  for (int i=1;i<=6;++i) {
    link_status=1;calls=0;fail_call=i;assert(!station_start("router","password"));
    assert(!station_online());fail_call=0;assert(station_stop());
  }
  missing=true;assert(!station_start("router","password"));missing=false;
  mailbox_error=1;assert(!station_start("router","password"));mailbox_error=0;
  assert(station_start("router","password"));link_status=1;dhcp_error=-1;
  assert(!station_online() && !iface.link);dhcp_error=0;assert(!station_online() && iface.link);
  radio_mode=WIFI_MODE_AP_ONLY;sequence.clear();
  assert(station_stop() && sequence.empty()); // no unsupported disconnect in AP-only
  assert(station_start("trial","password"));
  assert(radio_mode==WIFI_MODE_REPEATER && sequence=="IMPDSAKR");
  radio_mode=WIFI_MODE_AP_ONLY;calls=0;fail_call=2;
  assert(!station_start("trial","password") && radio_mode==WIFI_MODE_AP_ONLY);
  fail_call=0;mode_query_error=true;
  assert(!station_start("trial","password") && !station_stop());
  mode_query_error=false;
  // SDK link-up is not proof that this owner has started a DHCP client.
  assert(station_start("router","password"));
  iface.link=true;link_status=1;
  const int before=dhcp_calls;
  assert(!station_online() && dhcp_calls==before+1);
  assert(!station_online() && dhcp_calls==before+1);
  link_status=0;assert(!station_online());
  iface.link=true;link_status=1;
  assert(!station_online() && dhcp_calls==before+2);
  // Failed AP restoration must never reload a default-named hotspot.
  radio_mode=WIFI_MODE_AP_ONLY;calls=0;fail_call=3;sequence.clear();
  assert(!station_start("trial","password") && sequence=="IMP");
  fail_call=0;
  assert(station_start("router","password"));link_status=1;
  assert(!station_online());iface.ip_addr.addr=789;iface.lease=true;
  const int notified=ready_calls;ready_result=-1;
  assert(!station_online() && ready_calls==notified+1);
  ready_result=0;assert(station_online() && ready_calls==notified+2);
  assert(station_online() && ready_calls==notified+2);
  assert(station_dns_server(0)==0x01B2A8C0u && station_dns_server(1)==0 && station_dns_server(2)==0);
  // After a lost link the radio rejects the disconnect; retries must go on.
  link_status=0;calls=0;fail_call=1;
  unsigned idle=station_diagnostics().idle_disconnects;
  assert(station_stop() && station_diagnostics().idle_disconnects==idle+1);
  calls=0;fail_call=2;sequence.clear();
  assert(station_start("router","password") && sequence=="IDSAKR");
  assert(station_diagnostics().idle_disconnects==idle+2 && station_diagnostics().disconnect_result==-1);
  // A remaining association is still a failure.
  link_status=1;calls=0;fail_call=1;
  const unsigned stop_failures=station_diagnostics().stop_failures;
  assert(!station_stop() && station_diagnostics().stop_failures==stop_failures+1);
  calls=0;fail_call=2;
  assert(!station_start("router","password"));
  assert(!strcmp(station_diagnostics().failed_step,"disconnect"));
  fail_call=0;
  // Recovery steps never disconnect; only the radio step cycles the radio.
  radio_mode=WIFI_MODE_STA_ONLY;link_status=0;calls=0;sequence.clear();
  assert(station_recover(RecoveryStep::Reload,"router","password") && sequence=="R");
  sequence.clear();
  assert(station_recover(RecoveryStep::Radio,"router","password") && sequence=="01SAKR" && delayed==200);
  calls=0;fail_call=1;sequence.clear();
  assert(station_recover(RecoveryStep::Radio,"router","password") && sequence=="01SAKR");
  assert(station_diagnostics().radio_result==-1);
  calls=0;fail_call=1;
  assert(!station_recover(RecoveryStep::Reload,"router","password"));
  assert(station_diagnostics().reload_result==-1);
  fail_call=0;
  link_status=1;assert(!station_online());iface.ip_addr.addr=5;iface.lease=true;
  assert(station_online());
  for (uint8_t mode : {WIFI_MODE_AP_ONLY,WIFI_MODE_REPEATER}) {
    radio_mode=mode;sequence.clear();
    assert(!station_recover(RecoveryStep::Radio,"router","password") && sequence.empty());
  }
  radio_mode=WIFI_MODE_STA_ONLY;
  station_failure_event(0x1234);
  assert(station_diagnostics().failures==1 && station_diagnostics().failure_code==0x1234);
  // Associated with a lease, but nothing arrives: the gateway is asked, then it counts as offline.
  const auto poll=[](unsigned seconds,bool expected) {
    for (unsigned i=0;i<seconds;++i) {clock_ms+=1000;assert(station_online()==expected);}
  };
  assert(station_start("router","password"));link_status=1;assert(!station_online());
  iface.ip_addr.addr=7;iface.lease=true;iface.gw.addr=1;
  clock_ms=UINT32_MAX-30000;  // the clock wraps during the silence
  assert(station_online());arp_calls=0;
  poll(9,true);assert(arp_calls==0);poll(1,true);assert(arp_calls==1);
  station_frame_received();poll(59,true);assert(arp_calls>=5);
  station_frame_received();poll(1,true);poll(59,true);
  const unsigned silences=station_diagnostics().silences;
  poll(1,false);assert(station_diagnostics().silences==silences+1);
  const int probes=arp_calls;poll(300,false);
  assert(arp_calls>=probes+29 && station_diagnostics().silences==silences+1);
  assert(iface.lease && iface.link);
  station_frame_received();poll(1,true);
  // A failing transmission counts as an unanswered probe.
  arp_error=-1;poll(59,true);poll(1,false);arp_error=0;
  // A new association starts afresh.
  link_status=0;poll(1,false);link_status=1;poll(1,false);
  iface.ip_addr.addr=8;iface.lease=true;poll(60,true);poll(1,false);
  // A blocked main loop alone is not silence: probes must have gone unanswered.
  station_frame_received();poll(1,true);clock_ms+=120000;assert(station_online());
  poll(29,true);poll(1,false);
  // Without a gateway nobody has to answer.
  station_frame_received();iface.gw.addr=0;arp_calls=0;poll(300,true);assert(arp_calls==0);
  // Static address: online once the gateway has answered, without DHCP.
  const StaticIp fixed{0x3200A8C0,0x0100A8C0,0x00FFFFFF,0x0100A8C0,0x08080808};
  station_set_static_ip(fixed);
  assert(station_start("router","password"));link_status=1;
  const int leases=dhcp_calls;int ready=ready_calls;arp_calls=0;
  poll(5,false);assert(iface.ip_addr.addr==fixed.ip && iface.gw.addr==fixed.gateway && iface.link && iface.up);
  assert(arp_calls==5 && ready_calls==ready && dns_set[0]==fixed.dns1 && dns_set[1]==fixed.dns2);
  gateway_known=true;poll(1,true);assert(ready_calls==ready+1 && dhcp_calls==leases);
  // An expired ARP entry is not an outage; silence still is.
  gateway_known=false;poll(59,true);poll(1,false);station_frame_received();poll(1,true);
  // A lost link sets the address again and asks again.
  link_status=0;poll(1,false);assert(!iface.ip_addr.addr && !iface.link);
  link_status=1;poll(2,false);gateway_known=true;poll(1,true);assert(iface.ip_addr.addr==fixed.ip);
  // Wrong network: DHCP takes over after 30 seconds and stays for this association.
  gateway_known=false;link_status=0;poll(1,false);link_status=1;
  poll(30,false);assert(dhcp_calls==leases && station_diagnostics().static_fallbacks==0);
  poll(1,false);assert(station_diagnostics().static_fallbacks==1 && !iface.ip_addr.addr);
  assert(!dns_set[0] && !dns_set[1]);
  poll(1,false);assert(dhcp_calls==leases+1);
  iface.ip_addr.addr=9;iface.lease=true;poll(40,true);
  assert(dhcp_calls==leases+1 && station_diagnostics().static_fallbacks==1);
  // The next association tries the static address again.
  link_status=0;poll(1,false);link_status=1;poll(1,false);assert(iface.ip_addr.addr==fixed.ip && !iface.lease);
  gateway_known=true;poll(1,true);
  // An answer remembered from before the link was lost does not count.
  dns_set[0]=dns_set[1]=7;link_status=0;poll(1,false);assert(!dns_set[0] && !dns_set[1]);
  gateway_known=true;link_status=1;poll(5,false);gateway_known=true;poll(1,true);
  // An invalid or removed address means DHCP.
  for (const StaticIp& none : {StaticIp{},StaticIp{0x3200A8C0,0x0101A8C0,0x00FFFFFF,0,0}}) {
    const int before_dhcp=dhcp_calls;
    station_set_static_ip(none);assert(station_start("router","password"));link_status=1;
    poll(1,false);assert(dhcp_calls==before_dhcp+1 && !iface.ip_addr.addr);
  }
  const auto ip=[](unsigned a,unsigned b,unsigned c,unsigned d) {return uint32_t(a|b<<8|c<<16|d<<24);};
  const uint32_t me=ip(192,168,0,50),gw=ip(192,168,0,1),net=ip(255,255,255,0);
  assert(static_ip_valid({me,gw,net,0,0}) && static_ip_valid({me,gw,ip(255,255,0,0),gw,ip(8,8,8,8)}));
  assert(static_ip_valid({ip(10,0,0,1),ip(10,0,0,2),ip(255,255,255,252),0,0}));
  for (const StaticIp& bad : {StaticIp{0,gw,net,0,0},StaticIp{me,0,net,0,0},StaticIp{me,gw,0,0,0},
       StaticIp{me,me,net,0,0},StaticIp{me,ip(192,168,1,1),net,0,0},StaticIp{me,gw,ip(255,0,255,0),0,0},
       StaticIp{ip(192,168,0,255),gw,net,0,0},StaticIp{ip(192,168,0,0),gw,net,0,0},
       StaticIp{me,ip(192,168,0,255),net,0,0},StaticIp{me,gw,0xFFFFFFFF,0,0},
       StaticIp{ip(10,0,0,1),ip(10,0,0,0),ip(255,255,255,254),0,0},
       StaticIp{ip(127,0,0,5),ip(127,0,0,1),net,0,0},StaticIp{ip(224,0,0,5),ip(224,0,0,1),net,0,0},
       StaticIp{me,gw,net,ip(224,0,0,1),0},StaticIp{me,gw,net,0,ip(127,0,0,1)}}) assert(!static_ip_valid(bad));
  puts("SDK station: thread ownership, fresh leases, DNS servers, WPA2/AES, failure paths passed");
}
