// SPDX-License-Identifier: GPL-3.0-or-later
// Print the Home Assistant announcements of the lamp, for discovery_test.py.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>
#define USE_YLXD01YL_LIGHT
#define PSTR(x) x
#define snprintf_P snprintf
#define TOPSZ 151
#define MQTT_LWT_ONLINE "Online"
#define MQTT_LWT_OFFLINE "Offline"
#define S_LWT "LWT"
enum {CMND,STAT,TELE};
struct { struct { bool hass_discovery=false; } flag; } settings;
auto* Settings=&settings;
struct { char mqtt_topic[100]="tasmota_ABCDEF"; } TasmotaGlobal;
std::string response;
unsigned refreshed=0;
void ResponseClear() { response.clear(); }
void Append(const char* format,va_list args) {
  char text[2048]; const int n=vsnprintf(text,sizeof(text),format,args);
  assert(n>=0 && n<int(sizeof(text))); response+=text;
}
__attribute__((format(printf,1,2))) void Response_P(const char* format,...) {
  va_list args; va_start(args,format); response.clear(); Append(format,args); va_end(args);
}
__attribute__((format(printf,1,2))) void ResponseAppend_P(const char* format,...) {
  va_list args; va_start(args,format); Append(format,args); va_end(args);
}
void GetTopic_P(char* out,int prefix,const char* topic,const char* sub) {
  const char* names[]={"cmnd","stat","tele"}; snprintf(out,TOPSZ,"%s/%s/%s",names[prefix],topic,sub);
}
std::string NetworkUniqueId() { return "0123456789AB"; }
std::string NetworkMacAddress() { return "01:23:45:67:89:AB"; }
void MqttPublish(const char* topic,bool retained) { assert(retained); printf("%s\t%s\n",topic,response.c_str()); }
void YlxdNightLightRefresh() { ++refreshed; }
void YlxdDayLightRefresh() { ++refreshed; }
void YlxdStateRefresh() { ++refreshed; }
#include "lamp_discovery.inc"
int main(int argc,char**) {
  settings.flag.hass_discovery=argc>1;
  TasDiscoverLamp();
  assert(refreshed==3);
}
