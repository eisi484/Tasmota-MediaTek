/*
  xdrv_12_discovery.ino - MQTT Discovery support for Tasmota

  Copyright (C) 2021  Erik Montnemery, Federico Leoni and Theo Arends

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifdef USE_TASMOTA_DISCOVERY
#undef USE_HOME_ASSISTANT
/*********************************************************************************************\
 * Tasmota discovery
 *
 * Supported by latest versions of Home Assistant (with hatasmota) and TasmoManager.
 *
 * SetOption19 0   - [DiscoverOff 0] [Discover 1] Enables discovery (default)
 * SetOption19 1   - [DiscoverOff 1] [Discover 0] Disables discovery and removes retained message from MQTT server
 * SetOption73 1   - [DiscoverButton] Enable discovery for buttons
 * SetOption114 1  - [DiscoverSwitch] Enable discovery for switches
\*********************************************************************************************/

#define XDRV_12     12

void TasDiscoverMessage(void) {
  uint32_t ip_address = (uint32_t)WiFi.localIP();
  char* hostname = TasmotaGlobal.hostname;
//#if defined(ESP32) && CONFIG_IDF_TARGET_ESP32 && defined(USE_ETHERNET)
#if defined(ESP32) && defined(USE_ETHERNET)
  if (static_cast<uint32_t>(EthernetLocalIP()) != 0) {
    ip_address = (uint32_t)EthernetLocalIP();
    hostname = EthernetHostname();
  }
#endif
  Response_P(PSTR("{\"ip\":\"%_I\","                           // IP Address
                   "\"dn\":\"%s\","                            // Device Name
                   "\"fn\":["),                                // Friendly Names (start)
                   ip_address,
                   EscapeJSONString(SettingsText(SET_DEVICENAME)).c_str());

  uint32_t maxfn = (TasmotaGlobal.devices_present > MAX_FRIENDLYNAMES) ? MAX_FRIENDLYNAMES : (!TasmotaGlobal.devices_present) ? 1 : TasmotaGlobal.devices_present;
  for (uint32_t i = 0; i < MAX_FRIENDLYNAMES; i++) {
    char fname[TOPSZ];
    snprintf_P(fname, sizeof(fname), PSTR("\"%s\""), EscapeJSONString(SettingsText(SET_FRIENDLYNAME1 +i)).c_str());
    ResponseAppend_P(PSTR("%s%s"), (i > 0 ? "," : ""), (i < maxfn) ? fname : PSTR("null"));
  }

  bool TuyaMod = false;
#ifdef USE_TUYA_MCU
  TuyaMod = IsModuleTuya();
#endif
  bool iFanMod = false;
#ifdef ESP8266
  iFanMod = ((SONOFF_IFAN02 == TasmotaGlobal.module_type) || (SONOFF_IFAN03 == TasmotaGlobal.module_type));
#endif  // ESP8266

  ResponseAppend_P(PSTR("],"                                   // Friendly Names (end)
                   "\"hn\":\"%s\","                            // Host Name
                   "\"mac\":\"%s\","                           // Full MAC as Device id
                   "\"md\":\"%s\","                            // Module or Template Name
                   "\"ty\":%d,\"if\":%d,"                      // Flag for TuyaMCU and Ifan devices
                   "\"cam\":%d,"                               // Flag for ESP32-cam
                   "\"ofln\":\"" MQTT_LWT_OFFLINE "\","        // Payload Offline
                   "\"onln\":\"" MQTT_LWT_ONLINE "\","         // Payload Online
                   "\"state\":[\"%s\",\"%s\",\"%s\",\"%s\"],"  // State text for "OFF","ON","TOGGLE","HOLD"
                   "\"sw\":\"%s\","                            // Software Version
                   "\"t\":\"%s\","                             // Topic
                   "\"ft\":\"%s\","                            // Full Topic
                   "\"tp\":[\"%s\",\"%s\",\"%s\"],"            // Topics for command, stat and tele
                   "\"rl\":["),                                // Relays (start)
                   hostname,
                   NetworkUniqueId().c_str(),
                   ModuleName().c_str(),
                   TuyaMod, iFanMod,
#ifdef ESP32
                   TasmotaGlobal.camera_initialized,
#else
                   false,
#endif
                   GetStateText(0), GetStateText(1), GetStateText(2), GetStateText(3),
                   TasmotaGlobal.version,
                   TasmotaGlobal.mqtt_topic,
                   SettingsText(SET_MQTT_FULLTOPIC),
                   SettingsText(SET_MQTTPREFIX1),
                   SettingsText(SET_MQTTPREFIX2),
                   SettingsText(SET_MQTTPREFIX3));

  uint8_t light_idx = MAX_RELAYS_SET + 1;                      // Will store the starting position of the lights
  uint8_t light_subtype = 0;
  bool light_controller_isCTRGBLinked = false;
#ifdef USE_LIGHT
  light_subtype = Light.subtype;
  if (light_subtype > LST_NONE) {
    light_controller_isCTRGBLinked = light_controller.isCTRGBLinked();
    if (!light_controller_isCTRGBLinked) {                     // One or two lights present
      light_idx = TasmotaGlobal.devices_present - 2;
    } else {
      light_idx = TasmotaGlobal.devices_present - 1;
    }
  }

  if ((Light.device > 0) && Settings->flag3.pwm_multi_channels) {  // How many relays are light devices?
    light_idx = TasmotaGlobal.devices_present - light_subtype;
  }
#endif  // USE_LIGHT

  uint16_t Relay[MAX_RELAYS_SET] = { 0 };                      // Base array to store the relay type
  uint16_t Shutter[MAX_RELAYS_SET] = { 0 };                    // Array to store a temp list for shutters

#ifdef USE_SHUTTER
  if (Settings->flag3.shutter_mode) {
    for (uint32_t k = 0; k < TasmotaGlobal.shutters_present; k++) {
      uint8_t sr = ShutterGetStartRelay(k);
      if (sr > 0) {
        Shutter[sr-1] = Shutter[sr] = 1;
      } else {
        // terminate loop at first INVALID ShutterGetStartRelay(k).
        break;
      }
    }
  }
#endif  // USE_SHUTTER

  for (uint32_t i = 0; i < MAX_RELAYS_SET; i++) {
    if (i < TasmotaGlobal.devices_present) {
      if (Shutter[i] != 0) {                                   // Check if there are shutters present
        Relay[i] = 3;                                          // Relay is a shutter
      } else {
        if (i >= light_idx || (iFanMod && (0 == i))) {         // First relay on Ifan controls the light
          Relay[i] = 2;                                        // Relay is a light
        } else {
          if (!iFanMod) {                                      // Relays 2-4 for ifan are controlled by FANSPEED and don't need to be present if TasmotaGlobal.module_type = SONOFF_IFAN02 or SONOFF_IFAN03
            Relay[i] = 1;                                      // Simple Relay
          }
        }
      }
    }
    ResponseAppend_P(PSTR("%s%d"), (i > 0 ? "," : ""), Relay[i]); // Vector for the Official Integration
  }

  ResponseAppend_P(PSTR("],"                                   // Relays (end)
                        "\"swc\":["));                         // Switch modes (start)

  // Enable Discovery for Switches only if SetOption114 is enabled
  for (uint32_t i = 0; i < MAX_SWITCHES_SET; i++) {
    ResponseAppend_P(PSTR("%s%d"), (i > 0 ? "," : ""), (SwitchUsed(i) && Settings->flag5.mqtt_switches) ? Settings->switchmode[i] : -1);
  }

  ResponseAppend_P(PSTR("],"                                   // Switch modes (end)
                        "\"swn\":["));                         // Switch names (start)

  // Enable Discovery for Switches only if SetOption114 is enabled
  for (uint32_t i = 0; i < MAX_SWITCHES_SET; i++) {
    char sname[TOPSZ];
    snprintf_P(sname, sizeof(sname), PSTR("\"%s\""), GetSwitchText(i).c_str());
    ResponseAppend_P(PSTR("%s%s"), (i > 0 ? "," : ""), (SwitchUsed(i) && Settings->flag5.mqtt_switches) ? sname : PSTR("null"));
  }

  ResponseAppend_P(PSTR("],"                                   // Switch names (end)
                        "\"btn\":["));                         // Button flag (start)

  bool SerialButton = false;
  // Enable Discovery for Buttons only if SetOption73 is enabled
  for (uint32_t i = 0; i < MAX_KEYS_SET; i++) {
#ifdef ESP8266
    SerialButton = ((0 == i) && (SONOFF_DUAL == TasmotaGlobal.module_type ));
#endif  // ESP8266
    ResponseAppend_P(PSTR("%s%d"), (i > 0 ? "," : ""), (SerialButton ? 1 : (ButtonUsed(i)) && Settings->flag3.mqtt_buttons));
  }

  ResponseAppend_P(PSTR("],"                                   // Button flag (end)
                        "\"so\":{\"4\":%d,"                    // SetOptions
                                "\"11\":%d,"
                                "\"13\":%d,"
                                "\"17\":%d,"
                                "\"20\":%d,"
                                "\"30\":%d,"
                                "\"68\":%d,"
                                "\"73\":%d,"
                                "\"82\":%d,"
                                "\"114\":%d,"
                                "\"117\":%d},"
                        "\"lk\":%d,"                           // Light CTRGB linked
                        "\"lt_st\":%d,"                        // Light SubType
                        "\"bat\":%d,"                          // Battery operates yes/no
                        "\"dslp\":%d,"                         // Deepsleep configured yes/no
                        "\"sho\":["),                          // Shutter Options (start)
                        Settings->flag.mqtt_response,
                        Settings->flag.button_swap,
                        Settings->flag.button_single,
                        Settings->flag.decimal_text,
                        Settings->flag.not_power_linked,
                        Settings->flag.hass_light,
                        Settings->flag3.pwm_multi_channels,
                        Settings->flag3.mqtt_buttons,
                        Settings->flag4.alexa_ct_range,
                        Settings->flag5.mqtt_switches,
                        Settings->flag5.fade_fixed_duration,
                        light_controller_isCTRGBLinked,
                        light_subtype,
                        (Settings->battery_level_percent == 101) ? 0 : 1,
                        (Settings->deepsleep == 0) ? 0 : 1
                        );

  for (uint32_t i = 0; i < TasmotaGlobal.shutters_present; i++) {
#ifdef USE_SHUTTER
    ResponseAppend_P(PSTR("%s%d"), (i > 0 ? "," : ""), ShutterGetOptions(i));
#else
    ResponseAppend_P(PSTR("%s0"), (i > 0 ? "," : ""));
#endif  // USE_SHUTTER
  }

  ResponseAppend_P(PSTR("],"                                   // Shutter Options (end)
                        "\"sht\":["));                         // Shutter Tilt (start)
  for (uint32_t i = 0; i < TasmotaGlobal.shutters_present; i++) {
#ifdef USE_SHUTTER
    ResponseAppend_P(PSTR("%s[%d,%d,%d]"), (i > 0 ? "," : ""),
                          ShutterGetTiltConfig(0,i),
                          ShutterGetTiltConfig(1,i),
                          ShutterGetTiltConfig(2,i));
#else
    ResponseAppend_P(PSTR("%s[0,0,0]"), (i > 0 ? "," : ""));
#endif  // USE_SHUTTER
  }
  ResponseAppend_P(PSTR("],"                                   // Shutter Tilt (end)
                        "\"ver\":1}"));                        // Discovery version
}

#ifdef USE_YLXD01YL_LIGHT
/*********************************************************************************************\
 * YLXD01YL / Yeelight ceiling: the dedicated night LED (LampNight) is not a Tasmota light
 * channel, so hatasmota cannot show it. Announce it, the main LEDs as its exclusive
 * counterpart, and the lamp settings as Home Assistant MQTT entities that join the Tasmota
 * device through its MAC connection. SetOption19 1 removes them until the next restart.
 *
 * Each name can be changed in user_config_override.h: up to 32 bytes, no quotes or backslashes.
\*********************************************************************************************/

#ifndef LAMP_NAME_MAIN_LIGHT
#define LAMP_NAME_MAIN_LIGHT     "Main light"
#endif
#ifndef LAMP_NAME_NIGHT_LIGHT
#define LAMP_NAME_NIGHT_LIGHT    "Night light"
#endif
#ifndef LAMP_NAME_POWER_ON
#define LAMP_NAME_POWER_ON       "After power cut"
#endif
#ifndef LAMP_NAME_POWER_ON_0
#define LAMP_NAME_POWER_ON_0     "Main light"
#endif
#ifndef LAMP_NAME_POWER_ON_1
#define LAMP_NAME_POWER_ON_1     "Last used"
#endif
#ifndef LAMP_NAME_POWER_ON_2
#define LAMP_NAME_POWER_ON_2     "Night light"
#endif
#ifndef LAMP_NAME_POWER_ON_3
#define LAMP_NAME_POWER_ON_3     "By time"
#endif
#ifndef LAMP_NAME_POWER_ON_4
#define LAMP_NAME_POWER_ON_4     "By season"
#endif
#ifndef LAMP_NAME_NIGHT_START
#define LAMP_NAME_NIGHT_START    "Night light from"
#endif
#ifndef LAMP_NAME_NIGHT_END
#define LAMP_NAME_NIGHT_END      "Night light until"
#endif
#ifndef LAMP_NAME_RESTART
#define LAMP_NAME_RESTART        "Restart"
#endif
#ifndef LAMP_NAME_SILENCES
#define LAMP_NAME_SILENCES       "Connection silences"
#endif
// A name must fit into the message, and a quote would break the JSON text or the template list.
// The sketch builder removes default arguments, so none here.
struct LampName {
  static constexpr bool valid(const char* name, bool listed, unsigned length) {
    return !*name ? length > 0 :
           length < 32 && *name != '"' && *name != '\\' && !(listed && *name == '\'') &&
           valid(name + 1, listed, length + 1);
  }
};
static_assert(LampName::valid(LAMP_NAME_MAIN_LIGHT, false, 0), "LAMP_NAME_MAIN_LIGHT: 1 to 32 bytes, no double quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_NIGHT_LIGHT, false, 0), "LAMP_NAME_NIGHT_LIGHT: 1 to 32 bytes, no double quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_POWER_ON, false, 0), "LAMP_NAME_POWER_ON: 1 to 32 bytes, no double quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_POWER_ON_0, true, 0), "LAMP_NAME_POWER_ON_0: 1 to 32 bytes, no quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_POWER_ON_1, true, 0), "LAMP_NAME_POWER_ON_1: 1 to 32 bytes, no quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_POWER_ON_2, true, 0), "LAMP_NAME_POWER_ON_2: 1 to 32 bytes, no quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_POWER_ON_3, true, 0), "LAMP_NAME_POWER_ON_3: 1 to 32 bytes, no quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_POWER_ON_4, true, 0), "LAMP_NAME_POWER_ON_4: 1 to 32 bytes, no quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_NIGHT_START, false, 0), "LAMP_NAME_NIGHT_START: 1 to 32 bytes, no double quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_NIGHT_END, false, 0), "LAMP_NAME_NIGHT_END: 1 to 32 bytes, no double quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_RESTART, false, 0), "LAMP_NAME_RESTART: 1 to 32 bytes, no double quotes or backslashes");
static_assert(LampName::valid(LAMP_NAME_SILENCES, false, 0), "LAMP_NAME_SILENCES: 1 to 32 bytes, no double quotes or backslashes");
#define LAMP_POWER_ON_LIST "['" LAMP_NAME_POWER_ON_0 "','" LAMP_NAME_POWER_ON_1 "','" \
  LAMP_NAME_POWER_ON_2 "','" LAMP_NAME_POWER_ON_3 "','" LAMP_NAME_POWER_ON_4 "']"

// Announce one entity, or clear it with SetOption19 1. An empty command or state leaves out
// that topic; details holds further JSON members.
void TasDiscoverLampEntity(const char* component, const char* id, const char* name,
                           const char* command, const char* state, const char* details) {
  char topic[TOPSZ];
  ResponseClear();
  if (!Settings->flag.hass_discovery) {                        // SetOption19 0: announce
    Response_P(PSTR("{\"name\":\"%s\",\"uniq_id\":\"%s_%s\",%s"), name, NetworkUniqueId().c_str(), id, details);
    if (command[0]) {
      GetTopic_P(topic, CMND, TasmotaGlobal.mqtt_topic, command);
      ResponseAppend_P(PSTR(",\"cmd_t\":\"%s\""), topic);
    }
    if (state[0]) {
      GetTopic_P(topic, STAT, TasmotaGlobal.mqtt_topic, state);
      ResponseAppend_P(PSTR(",\"stat_t\":\"%s\""), topic);
    }
    GetTopic_P(topic, TELE, TasmotaGlobal.mqtt_topic, S_LWT);
    ResponseAppend_P(PSTR(",\"avty_t\":\"%s\",\"pl_avail\":\"" MQTT_LWT_ONLINE "\",\"pl_not_avail\":\"" MQTT_LWT_OFFLINE "\","
                          "\"dev\":{\"cns\":[[\"mac\",\"%s\"]]}}"), topic, NetworkMacAddress().c_str());
  }
  snprintf_P(topic, sizeof(topic), PSTR("homeassistant/%s/%s_%s/config"), component, NetworkUniqueId().c_str(), id);
  MqttPublish(topic, true);
}

void TasDiscoverLamp(void) {
  // Earlier builds announced the night LED as a switch: remove that entity.
  char stopic[TOPSZ];
  ResponseClear();
  snprintf_P(stopic, sizeof(stopic), PSTR("homeassistant/switch/%s_lampnight/config"), NetworkUniqueId().c_str());
  MqttPublish(stopic, true);

  // Home Assistant assumes transition and flash support; the lamp has no flash.
  TasDiscoverLampEntity("light", "nightlight", LAMP_NAME_NIGHT_LIGHT, "LampNightLight", "NIGHTLIGHT",
    "\"ic\":\"mdi:weather-night\",\"schema\":\"json\",\"brightness\":true,\"bri_scl\":100,"
    "\"sup_clrm\":[\"brightness\"],\"flash\":false");
  // The main (daylight) LEDs as the night LED's counterpart: on only while daylight is
  // selected, so the two lights are never on together (LampDayLight).
  TasDiscoverLampEntity("light", "daylight", LAMP_NAME_MAIN_LIGHT, "LampDayLight", "DAYLIGHT",
    "\"ic\":\"mdi:ceiling-light\",\"schema\":\"json\",\"brightness\":true,\"bri_scl\":100,"
    "\"sup_clrm\":[\"color_temp\"],\"color_temp_kelvin\":true,\"min_kelvin\":2700,\"max_kelvin\":6500,"
    "\"flash\":false");
  TasDiscoverLampEntity("select", "poweronmode", LAMP_NAME_POWER_ON, "LampPowerOnMode", "LAMPSTATE",
    "\"ic\":\"mdi:power-settings\",\"ent_cat\":\"config\",\"ops\":[\"" LAMP_NAME_POWER_ON_0 "\",\""
    LAMP_NAME_POWER_ON_1 "\",\"" LAMP_NAME_POWER_ON_2 "\",\"" LAMP_NAME_POWER_ON_3 "\",\"" LAMP_NAME_POWER_ON_4 "\"],"
    "\"val_tpl\":\"{{ " LAMP_POWER_ON_LIST "[value_json.PowerOnMode] }}\","
    "\"cmd_tpl\":\"{{ " LAMP_POWER_ON_LIST ".index(value) }}\"");
  TasDiscoverLampEntity("text", "nightstart", LAMP_NAME_NIGHT_START, "LampNightStart", "LAMPSTATE",
    "\"ic\":\"mdi:clock-start\",\"ent_cat\":\"config\",\"min\":5,\"max\":5,"
    "\"pattern\":\"^([01][0-9]|2[0-3]):[0-5][0-9]$\",\"val_tpl\":\"{{ value_json.NightStart }}\"");
  TasDiscoverLampEntity("text", "nightend", LAMP_NAME_NIGHT_END, "LampNightEnd", "LAMPSTATE",
    "\"ic\":\"mdi:clock-end\",\"ent_cat\":\"config\",\"min\":5,\"max\":5,"
    "\"pattern\":\"^([01][0-9]|2[0-3]):[0-5][0-9]$\",\"val_tpl\":\"{{ value_json.NightEnd }}\"");
  TasDiscoverLampEntity("button", "restart", LAMP_NAME_RESTART, "Restart", "",
    "\"dev_cla\":\"restart\",\"ent_cat\":\"config\",\"pl_prs\":\"1\"");
  TasDiscoverLampEntity("sensor", "silences", LAMP_NAME_SILENCES, "", "LAMPSTATE",
    "\"ic\":\"mdi:lan-disconnect\",\"ent_cat\":\"diagnostic\",\"stat_cla\":\"total_increasing\","
    "\"val_tpl\":\"{{ value_json.Silences }}\"");
  // Publish the states again
  YlxdNightLightRefresh();
  YlxdDayLightRefresh();
  YlxdStateRefresh();
}
#endif  // USE_YLXD01YL_LIGHT

void TasDiscovery(void) {
  TasmotaGlobal.masterlog_level = LOG_LEVEL_DEBUG_MORE;        // Hide topic on clean and remove use weblog 4 to show it

  ResponseClear();                                             // Clear retained message
  if (!Settings->flag.hass_discovery) {                        // SetOption19 - Clear retained message
    TasDiscoverMessage();                                      // Build discovery message
  }
  char stopic[TOPSZ];
  snprintf_P(stopic, sizeof(stopic), PSTR("tasmota/discovery/%s/config"), NetworkUniqueId().c_str());
  MqttPublish(stopic, true);

  if (!Settings->flag.hass_discovery) {                        // SetOption19 - Clear retained message
    Response_P(PSTR("{\"sn\":"));
    MqttShowSensor(true);
    ResponseAppend_P(PSTR(",\"ver\":1}"));
  }
  snprintf_P(stopic, sizeof(stopic), PSTR("tasmota/discovery/%s/sensors"), NetworkUniqueId().c_str());
  MqttPublish(stopic, true);

#ifdef USE_YLXD01YL_LIGHT
  TasDiscoverLamp();
#endif  // USE_YLXD01YL_LIGHT

  TasmotaGlobal.masterlog_level = LOG_LEVEL_NONE;              // Restore WebLog state
}

void TasRediscover(void) {
  TasmotaGlobal.discovery_counter = 1;                         // Delayed discovery or clear retained messages
}

void TasDiscoverInit(void) {
  if (ResetReason() != REASON_DEEP_SLEEP_AWAKE) {
    Settings->flag.hass_discovery = 0;                         // SetOption19 - Enable Tasmota discovery and Disable legacy Hass discovery
    TasmotaGlobal.discovery_counter = 10;                      // Delayed discovery
  }
}

/*********************************************************************************************\
 * Stubs replacing legacy Hass discovery
\*********************************************************************************************/

void HAssPublishStatus(void) { return; }
void HAssDiscover(void) { TasRediscover(); }

/*********************************************************************************************\
 * Commands
 *
 * Discover 0        - Disables discovery and removes retained message from MQTT server
 * Discover 1        - Enables discovery (default)
 * DiscoverOff 0     - Enables discovery (default)
 * DiscoverOff 1     - Disables discovery and removes retained message from MQTT server
 * DiscoverButton 1  - Enable discovery for buttons
 * DiscoverSwitch 1  - Enable discovery for switches
\*********************************************************************************************/

const char kTasDiscoverCommands[] PROGMEM = "Discover|"        // Prefix
  // SetOption synonyms
  "Off|Button|Switch|"
  // Commands
  "|";

SO_SYNONYMS(kTasDiscoverSynonyms,
  19, 73, 114 );

void (* const TasDiscoverCommand[])(void) PROGMEM = {
  &CmndTasDiscover };

void CmndTasDiscover(void) {
  if (XdrvMailbox.payload >= 0) {
    Settings->flag.hass_discovery = !(XdrvMailbox.payload & 1);  // SetOption19 - Tasmota discovery (0)
    TasRediscover();
  }
  ResponseCmndChar(GetStateText(!Settings->flag.hass_discovery));
}

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv12(uint32_t function) {
  bool result = false;

  if (Settings->flag.mqtt_enabled) {                           // SetOption3 - Enable MQTT
    switch (function) {
    case FUNC_EVERY_SECOND:
      if (TasmotaGlobal.discovery_counter) {
        TasmotaGlobal.discovery_counter--;
        if (!TasmotaGlobal.discovery_counter) {
          TasDiscovery();                                      // Send the topics for discovery
        }
      }
      break;
    case FUNC_COMMAND:
      result = DecodeCommand(kTasDiscoverCommands, TasDiscoverCommand, kTasDiscoverSynonyms);
      break;
    case FUNC_MQTT_SUBSCRIBE:
      if (0 == Mqtt.initial_connection_state) {
        TasRediscover();
      }
      break;
    case FUNC_MQTT_INIT:
      TasDiscoverInit();
      break;
    case FUNC_ACTIVE:
      result = true;
      break;
    }
  }
  return result;
}

#endif  // USE_TASMOTA_DISCOVERY
