// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(USE_LIGHT) && defined(USE_YLXD01YL_LIGHT)
#define XLGT_12 12
#include "ylxd01yl_fade.h"
#include "ylxd01yl_clock.h"
#include <platform/sdk_network.h>
#ifdef MT7697_LAMP_CEILING4
#include "ylxd01yl_ambient.h"
#endif

ylxd01yl::Pwm YlxdPwm;
bool YlxdReady = false;
ylxd01yl::Fade YlxdFade;
// Last requests. Repeated FUNC_SET_CHANNELS calls must not restart a running fade: a group
// switch triggers a second one, and on the Ceiling 4 either light can trigger it.
struct YlxdRequests {
  ylxd01yl::Duties white{};
  uint32_t white_brightness=0xffffffff;
  uint8_t night=0xff;
#ifdef MT7697_LAMP_CEILING4
  ylxd01yl::Rgb ambient{};
  uint32_t ambient_brightness=0xffffffff;
#endif
} YlxdRequest;
#ifdef MT7697_LAMP_CEILING4
// Ceiling 4: Tasmota split light (SetOption37 128). Power1/Dimmer1/Color is the ambient
// RGB light, Power2/Dimmer2/CT the white group (daylight or, with LampNight, night LED).
ylxd01yl::AmbientFade YlxdAmbientFade;
constexpr uint32_t kYlxdWhitePower = 2, kYlxdAmbientPower = 1;
constexpr uint32_t kYlxdWhiteDimmer = 2, kYlxdWhiteDevice = 2;
#else
constexpr uint32_t kYlxdWhitePower = 0xff, kYlxdAmbientPower = 0;
constexpr uint32_t kYlxdWhiteDimmer = 0, kYlxdWhiteDevice = 1;
#endif
int32_t YlxdTransition = -1;  // duration in ms requested for the next change only, -1 none
bool YlxdNightOff = false;    // night LED fading out on request: select daylight afterwards
uint8_t YlxdWhiteDimmer(void) { return light_state.getDimmer(kYlxdWhiteDimmer); }
bool YlxdWhitePower(void) { return Light.power & kYlxdWhitePower; }

bool YlxdApply(void) {
  if (!YlxdReady) return false;
  const auto duty = YlxdFade.current();
  bool ok = Settings->lamp_night ? YlxdPwm.night(duty.night) :
                                 YlxdPwm.daylight(duty.warm,duty.cold);
#ifdef MT7697_LAMP_CEILING4
  const auto ambient = YlxdAmbientFade.current();
  ok = ok && YlxdPwm.ambient(ambient.r,ambient.g,ambient.b);
#endif
  if (!ok) {
    YlxdReady = false;
    AddLog(LOG_LEVEL_ERROR, PSTR("LGT: YLXD01YL PWM failed; outputs disabled"));
  }
  return ok;
}

// Select daylight or the night LED for the white group. Keeps power unchanged and restores
// that group's dimmer.
// The sketch builder generates prototypes, so no default arguments here.
void YlxdSwitchGroup(uint32_t night, bool publish) {
  YlxdNightOff = false;
  if (Settings->lamp_night == night) return;
  if (Settings->lamp_night) Settings->lamp_night_dimmer=YlxdWhiteDimmer();
  else Settings->lamp_day_dimmer=YlxdWhiteDimmer();
  Settings->lamp_night = night;
  light_controller.changeDimmer(Settings->lamp_night ?
      Settings->lamp_night_dimmer : Settings->lamp_day_dimmer, kYlxdWhiteDimmer);
  Light.update=true;
  if (Settings->save_data) TasmotaGlobal.save_data_counter = 2;
  if (publish && Settings->flag3.hass_tele_on_power) MqttPublishTeleState();
}

// Schedule (LampPowerOnMode 3 and 4): the group is chosen on a power-on and whenever the
// white group is switched on without naming a group. It never changes a light that is on,
// except for the one decision that had to wait for the time after a power cut.
bool YlxdPending = false;     // started without a valid time: decide once it is known
bool YlxdExplicit = false;    // group chosen while off: the next switch-on keeps it
bool YlxdWasOn = false, YlxdFirstFrame = true;
bool YlxdScheduled(void) { return Settings->lamp_power_on_mode >= 3; }
bool YlxdScheduledNight(void) {
  YlxdPending = !RtcTime.valid;
  if (!RtcTime.valid) return true;  // Unknown time: no bright light at night.
  const unsigned minute = RtcTime.hour * 60 + RtcTime.minute;
  if (Settings->lamp_power_on_mode == 4) {
    // 20:00 in standard time, 22:00 in daylight saving time (Timezone 99), until 07:00.
    const bool summer = Settings->timezone == 99 &&
        RtcTimeZoneOffset(Rtc.utc_time) == uint32_t(Settings->toffset[1] * 60);
    return ylxd01yl::isNight(minute, (summer ? 22 : 20) * 60, 7 * 60);
  }
  return ylxd01yl::isNight(minute, Settings->lamp_night_start, Settings->lamp_night_end);
}
void YlxdSchedulePoll(void) {
  if (!YlxdPending || !RtcTime.valid) return;
  if (YlxdScheduled() && YlxdWhitePower()) YlxdSwitchGroup(YlxdScheduledNight(), true);
  YlxdPending = false;
}
void YlxdSelectNight(uint32_t night) {
  YlxdExplicit = !YlxdWhitePower();
  YlxdPending = false;
  YlxdSwitchGroup(night, true);
}

// Kelvin for a CT in mired; the end points map to the stock table's 2700 K and 6500 K.
unsigned YlxdKelvin(unsigned mired) {
  if (mired >= ylxd01yl::kWarmMired) return 2700;
  if (mired <= ylxd01yl::kColdMired) return 6500;
  return 1000000u / mired;
}
unsigned YlxdMired(unsigned kelvin) {
  if (kelvin <= 2700) return ylxd01yl::kWarmMired;
  if (kelvin >= 6500) return ylxd01yl::kColdMired;
  const unsigned mired = (1000000u + kelvin / 2) / kelvin;
  return mired > ylxd01yl::kWarmMired ? ylxd01yl::kWarmMired :
         mired < ylxd01yl::kColdMired ? ylxd01yl::kColdMired : mired;
}

// Value of `key` in a JSON-ish command payload, or -1.
int YlxdJsonInt(const char* data, const char* key) {
  const char* p = strstr(data, key);
  if (!p) return -1;
  p = strchr(p, ':');
  return p ? atoi(p + 1) : -1;
}
// JSON "transition" in seconds, as sent by Home Assistant, for this change only.
void YlxdRequestTransition(const char* data) {
  const char* p = data[0] == '{' ? strstr(data, "\"transition\"") : nullptr;
  if (p) p = strchr(p, ':');
  if (!p) return;
  p += 1 + strspn(p + 1, " ");
  if (*p < '0' || *p > '9') return;
  uint32_t ms = 0;
  for (; *p >= '0' && *p <= '9'; ++p) if (ms < 3600) ms = ms * 10 + *p - '0';
  ms = ms > 3600 ? 3600000 : ms * 1000;
  if (*p == '.') {
    for (uint32_t unit = 100; unit && *++p >= '0' && *p <= '9'; unit /= 10) ms += (*p - '0') * unit;
  }
  YlxdTransition = ms > 3600000 ? 3600000 : ms;
  Light.update = true;  // Used up by this change even if nothing else differs
}
// Requested state of a LampNightLight or LampDayLight payload: 1 on, 0 off, -1 invalid.
// A plain number is a brightness. JSON without a state means on.
int YlxdRequestedState(const char* data) {
  if (data[0] >= '0' && data[0] <= '9') {
    const int brightness = atoi(data);
    return brightness > 100 ? -1 : brightness > 0;
  }
  if (data[0] == '{') {
    data = strstr(data, "\"state\"");
    if (!data) return 1;
    data = strchr(data + 7, ':');
    if (!data) return -1;
    data += 1 + strspn(data + 1, " \"");
  }
  const size_t size = strcspn(data, "\" ,}");
  if (size == 2 && !strncasecmp(data, "on", 2)) return 1;
  if (size == 3 && !strncasecmp(data, "off", 3)) return 0;
  return -1;
}

// Night LED as its own light (Home Assistant JSON schema): on = night selected and the
// white group powered. State goes retained to stat/<topic>/NIGHTLIGHT on every change.
struct { int16_t state=-1, brightness=-1; } YlxdNightPublished;
void YlxdNightLightRefresh(void) { YlxdNightPublished.state = -1; }
bool YlxdNightLightOn(void) { return Settings->lamp_night && YlxdWhitePower(); }
uint8_t YlxdNightLightBrightness(void) {
  return Settings->lamp_night ? YlxdWhiteDimmer() : Settings->lamp_night_dimmer;
}
void YlxdNightLightResponse(void) {
  Response_P(PSTR("{\"state\":\"%s\",\"brightness\":%u}"),
             YlxdNightLightOn() ? "ON" : "OFF", YlxdNightLightBrightness());
}
void YlxdNightLightPublish(void) {
  const int16_t state = YlxdNightLightOn(), brightness = YlxdNightLightBrightness();
  if (!MqttIsConnected() ||
      (state == YlxdNightPublished.state && brightness == YlxdNightPublished.brightness)) return;
  YlxdNightPublished.state = state;
  YlxdNightPublished.brightness = brightness;
  char topic[TOPSZ];
  GetTopic_P(topic, STAT, TasmotaGlobal.mqtt_topic, PSTR("NIGHTLIGHT"));
  YlxdNightLightResponse();
  MqttPublish(topic, true);
}

// LampNightLight {"state":"ON","brightness":40} | {"state":"OFF"} | ON | OFF | 1..100
// JSON may add "transition" in seconds.
// ON selects the night LED (with brightness 1..100 if given) and powers the white group;
// OFF switches it off and selects daylight again, so the main light starts as daylight.
void CmndLampNightLight(void) {
  if (XdrvMailbox.data_len) {
    const char* data = XdrvMailbox.data;
    const int on = YlxdRequestedState(data);
    const int brightness = data[0] == '{' ? YlxdJsonInt(data, "\"brightness\"") : atoi(data);
    if (on > 0) {
      YlxdSelectNight(1);
      YlxdRequestTransition(data);
      if (brightness >= 1 && brightness <= 100) {
        light_controller.changeDimmer(brightness, kYlxdWhiteDimmer);
        Settings->lamp_night_dimmer = brightness;
        Light.update = true;
      }
      if (!YlxdWhitePower()) ExecuteCommandPower(kYlxdWhiteDevice, POWER_ON, SRC_LIGHT);
    } else if (!on && Settings->lamp_night) {
      bool fading = YlxdNightOff;
      if (YlxdWhitePower()) {
        YlxdRequestTransition(data);
        fading = YlxdTransition > 0;
        ExecuteCommandPower(kYlxdWhiteDevice, POWER_OFF, SRC_LIGHT);
      } else if (fading) {
        YlxdRequestTransition(data);  // 0 ends the fade now
      }
      // Not a choice for the next switch-on: the schedule still decides then.
      YlxdPending = YlxdExplicit = false;
      if (fading) YlxdNightOff = true;  // Changing the group now would end the fade
      else YlxdSwitchGroup(0, true);
    }
  }
  YlxdNightLightResponse();
}
// Main (daylight) LEDs as their own light, the counterpart of LampNightLight: on = daylight
// selected and the white group powered, so the two lights are never on together.
// State goes retained to stat/<topic>/DAYLIGHT on every change.
struct { int16_t state=-1, brightness=-1; int32_t kelvin=-1; } YlxdDayPublished;
void YlxdDayLightRefresh(void) { YlxdDayPublished.state = -1; }
bool YlxdDayLightOn(void) { return !Settings->lamp_night && YlxdWhitePower(); }
uint8_t YlxdDayLightBrightness(void) {
  return Settings->lamp_night ? Settings->lamp_day_dimmer : YlxdWhiteDimmer();
}
void YlxdDayLightResponse(void) {
  Response_P(PSTR("{\"state\":\"%s\",\"brightness\":%u,\"color_mode\":\"color_temp\",\"color_temp\":%u}"),
             YlxdDayLightOn() ? "ON" : "OFF", YlxdDayLightBrightness(),
             YlxdKelvin(light_state.getCT()));
}
void YlxdDayLightPublish(void) {
  const int16_t state = YlxdDayLightOn(), brightness = YlxdDayLightBrightness();
  const int32_t kelvin = YlxdKelvin(light_state.getCT());
  if (!MqttIsConnected() ||
      (state == YlxdDayPublished.state && brightness == YlxdDayPublished.brightness &&
       kelvin == YlxdDayPublished.kelvin)) return;
  YlxdDayPublished.state = state;
  YlxdDayPublished.brightness = brightness;
  YlxdDayPublished.kelvin = kelvin;
  char topic[TOPSZ];
  GetTopic_P(topic, STAT, TasmotaGlobal.mqtt_topic, PSTR("DAYLIGHT"));
  YlxdDayLightResponse();
  MqttPublish(topic, true);
}

// LampDayLight {"state":"ON","brightness":40,"color_temp":4000} | {"state":"OFF"} | ON | OFF | 0..100
// ON selects daylight (leaving the night LED), applies brightness 1..100 and colour
// temperature in Kelvin if given, and powers the white group. OFF switches the white group
// off only while daylight is selected; with the night LED on it changes nothing.
void CmndLampDayLight(void) {
  if (XdrvMailbox.data_len) {
    const char* data = XdrvMailbox.data;
    const int on = YlxdRequestedState(data);
    const int brightness = data[0] == '{' ? YlxdJsonInt(data, "\"brightness\"") : atoi(data);
    const int kelvin = YlxdJsonInt(data, "\"color_temp\"");
    if (on > 0) {
      YlxdSelectNight(0);
      YlxdRequestTransition(data);
      if (brightness >= 1 && brightness <= 100) {
        light_controller.changeDimmer(brightness, kYlxdWhiteDimmer);
        Settings->lamp_day_dimmer = brightness;
      }
      if (kelvin > 0) LightSetColorTemp(YlxdMired(kelvin));
      Light.update = true;
      if (!YlxdWhitePower()) ExecuteCommandPower(kYlxdWhiteDevice, POWER_ON, SRC_LIGHT);
    } else if (!on && !Settings->lamp_night && (YlxdWhitePower() || YlxdFade.active())) {
      YlxdRequestTransition(data);
      if (YlxdWhitePower()) ExecuteCommandPower(kYlxdWhiteDevice, POWER_OFF, SRC_LIGHT);
    }
  }
  YlxdDayLightResponse();
}

// Settings and diagnostics for Home Assistant, retained in stat/<topic>/LAMPSTATE on every change.
struct { int32_t mode=-1, start=-1, end=-1; uint32_t silences=0; } YlxdStatePublished;
void YlxdStateRefresh(void) { YlxdStatePublished.mode = -1; }
void YlxdStatePublish(void) {
  const int32_t mode = Settings->lamp_power_on_mode;
  const int32_t start = Settings->lamp_night_start, end = Settings->lamp_night_end;
  const uint32_t silences = mt7697::station_diagnostics().silences;
  if (!MqttIsConnected() ||
      (mode == YlxdStatePublished.mode && start == YlxdStatePublished.start &&
       end == YlxdStatePublished.end && silences == YlxdStatePublished.silences)) return;
  YlxdStatePublished.mode = mode;
  YlxdStatePublished.start = start;
  YlxdStatePublished.end = end;
  YlxdStatePublished.silences = silences;
  char topic[TOPSZ];
  GetTopic_P(topic, STAT, TasmotaGlobal.mqtt_topic, PSTR("LAMPSTATE"));
  Response_P(PSTR("{\"PowerOnMode\":%d,\"NightStart\":\"%02d:%02d\",\"NightEnd\":\"%02d:%02d\",\"Silences\":%u}"),
             int(mode), int(start / 60), int(start % 60), int(end / 60), int(end % 60), unsigned(silences));
  MqttPublish(topic, true);
}

void CmndLampNight(void) {
  if (XdrvMailbox.data_len && XdrvMailbox.payload >= 0 && XdrvMailbox.payload <= 1) {
    YlxdSelectNight(XdrvMailbox.payload);
  }
  Response_P(PSTR("{\"LampNight\":%d,\"LampReady\":%s}"),
             Settings->lamp_night, YlxdReady ? "true" : "false");
}

// LampPowerOnMode 0: the white group starts as daylight after a power cut (default).
// LampPowerOnMode 1: it starts with the group used last (daylight or night LED).
// LampPowerOnMode 2: it starts as the night LED.
// LampPowerOnMode 3: it starts as the night LED between LampNightStart and LampNightEnd.
// LampPowerOnMode 4: the same with fixed seasonal times, see YlxdScheduledNight().
// Software restarts and OTA always keep the last group.
void CmndLampPowerOnMode(void) {
  if (XdrvMailbox.data_len && XdrvMailbox.payload >= 0 && XdrvMailbox.payload <= 4) {
    YlxdPending = YlxdExplicit = false;
    Settings->lamp_power_on_mode = XdrvMailbox.payload;
    if (Settings->save_data) TasmotaGlobal.save_data_counter = 2;
  }
  Response_P(PSTR("{\"LampPowerOnMode\":%u}"), Settings->lamp_power_on_mode);
}
// LampNightStart 22:00, LampNightEnd 06:00: local times for LampPowerOnMode 3.
void YlxdNightBoundary(bool start) {
  uint16_t& value = start ? Settings->lamp_night_start : Settings->lamp_night_end;
  const int minute = ylxd01yl::parseMinute(XdrvMailbox.data, XdrvMailbox.data_len);
  if (minute >= 0 && minute != (start ? Settings->lamp_night_end : Settings->lamp_night_start)) {
    value = minute;
    if (Settings->save_data) TasmotaGlobal.save_data_counter = 2;
  }
  Response_P(PSTR("{\"LampNight%s\":\"%02u:%02u\"}"), start ? "Start" : "End", value / 60, value % 60);
}
void CmndLampNightStart(void) { YlxdNightBoundary(true); }
void CmndLampNightEnd(void) { YlxdNightBoundary(false); }
void CmndLampStatus(void) {
  ylxd01yl::PwmStatus state;
  const bool ok = YlxdPwm.status(state);
  const auto target = YlxdFade.target();
  Response_P(PSTR("{\"LampStatus\":{\"Night\":%d,\"Ready\":%s,\"Readback\":%s,"
                   "\"Fading\":%s,\"DayDimmer\":%u,\"NightDimmer\":%u,\"Target\":[%u,%u,%u],"
                   "\"Duty\":[%u,%u,%u],\"Hz\":[%u,%u,%u],\"Running\":[%u,%u,%u]"),
      Settings->lamp_night,YlxdReady?"true":"false",ok?"true":"false",
      YlxdFade.active()?"true":"false",Settings->lamp_day_dimmer,Settings->lamp_night_dimmer,
      target.warm,target.cold,target.night,
      state.duty[0],state.duty[1],state.duty[2],
      state.frequency[0],state.frequency[1],state.frequency[2],
      state.running[0],state.running[1],state.running[2]);
#ifdef MT7697_LAMP_CEILING4
  const auto ambient = YlxdAmbientFade.target();
  ResponseAppend_P(PSTR(",\"Ambient\":{\"Fading\":%s,\"Target\":[%u,%u,%u],"
                        "\"Duty\":[%u,%u,%u],\"Hz\":[%u,%u,%u],\"Running\":[%u,%u,%u]}"),
      YlxdAmbientFade.active()?"true":"false",ambient.r,ambient.g,ambient.b,
      state.duty[3],state.duty[4],state.duty[5],
      state.frequency[3],state.frequency[4],state.frequency[5],
      state.running[3],state.running[4],state.running[5]);
#endif
  ResponseAppend_P(PSTR("}}"));
}
const char kYlxdCommands[] PROGMEM = "Lamp|Night|Status|NightLight|DayLight|PowerOnMode|NightStart|NightEnd";
void (* const YlxdCommands[])(void) PROGMEM = { &CmndLampNight, &CmndLampStatus, &CmndLampNightLight,
                                                &CmndLampDayLight, &CmndLampPowerOnMode,
                                                &CmndLampNightStart, &CmndLampNightEnd };
int8_t YlxdPowerOnGroup = -1;  // group to select in FUNC_PRE_INIT, -1 none

bool Xlgt12(uint32_t function) {
  switch (function) {
    case FUNC_MODULE_INIT:
      if (Settings->lamp_config_version == 0) {
        Settings->lamp_night = 0;
        // First lighting-capable boot must not restore the network-only
        // build's synthetic relay power bit as full lamp brightness.
        Settings->power = 0;
        Settings->poweronstate = 0;
        Settings->light_dimmer = 10;
        memset(Settings->light_color,0,sizeof(Settings->light_color));
        Settings->light_color[3] = 255; // Cold white, normal CCT mode.
#ifdef MT7697_LAMP_CEILING4
        // Split light: RGB at full scale with Dimmer1 in light_dimmer, white stored at its
        // actual level. Stock defaults: ambient orange 0xFF8000 at 100%, cold white 10%.
        Settings->light_dimmer = 100;
        Settings->light_color[0] = 255;
        Settings->light_color[1] = 128;
        Settings->light_color[3] = 26;
#endif
      }
      if (Settings->lamp_config_version < 2) {
        // Stock uses linear requested brightness for both groups. In particular,
        // gamma correction can quantize low night brightness to a zero frame.
        Settings->light_correction = 0;
        Settings->lamp_config_version = 2;
      }
      if (Settings->lamp_config_version < 3) {
#ifdef MT7697_LAMP_CEILING4
        Settings->lamp_day_dimmer=10;
        Settings->lamp_night_dimmer=5;
#else
        Settings->lamp_day_dimmer=Settings->lamp_night ? 10 : Settings->light_dimmer;
        Settings->lamp_night_dimmer=Settings->lamp_night ? Settings->light_dimmer : 5;
#endif
        Settings->light_fade=1;
        Settings->lamp_config_version=3;
      }
      if (Settings->lamp_config_version < 4) {
        Settings->lamp_power_on_mode=0;
        Settings->lamp_config_version=4;
      }
      if (Settings->lamp_config_version < 5 || Settings->lamp_night_start >= 1440 ||
          Settings->lamp_night_end >= 1440 || Settings->lamp_night_start == Settings->lamp_night_end) {
        Settings->lamp_night_start=22*60;
        Settings->lamp_night_end=6*60;
        if (Settings->lamp_config_version < 5) {
          if (Settings->lamp_power_on_mode > 2) Settings->lamp_power_on_mode=0;
          Settings->lamp_config_version=5;
        }
      }
      Settings->light_correction=0;
      Settings->lamp_night = Settings->lamp_night == 1;
      if (Settings->lamp_power_on_mode > 4) Settings->lamp_power_on_mode = 0;
      YlxdPending = YlxdExplicit = YlxdWasOn = YlxdNightOff = false;
      YlxdTransition = -1;
      YlxdFirstFrame = true;
      YlxdRequest = YlxdRequests{};
      // After a power cut (wall switch, relay) start as daylight (LampPowerOnMode 0) or the
      // night LED (2) or by schedule (3, 4); 1 keeps the last group. The group is switched in FUNC_PRE_INIT, once
      // the light state holds the dimmers.
      YlxdPowerOnGroup = -1;
      if (ResetReason() == REASON_DEFAULT_RST && Settings->lamp_power_on_mode != 1) {
        YlxdPowerOnGroup = YlxdScheduled() ? YlxdScheduledNight() :
                           Settings->lamp_power_on_mode == 2;
      }
      Settings->flag3.pwm_multi_channels = false;
      Settings->flag4.pwm_ct_mode = false;
#ifdef MT7697_LAMP_CEILING4
      Settings->param[P_RGB_REMAP] = 128;  // SetOption37 128: RGB and white are separate lights
      TasmotaGlobal.light_type = LT_RGBWC;
#else
      Settings->param[P_RGB_REMAP] = 0;
      TasmotaGlobal.light_type = LT_CW;
#endif
      TasmotaGlobal.light_driver = XLGT_12;
      YlxdReady = YlxdPwm.begin();
      AddLog(YlxdReady ? LOG_LEVEL_INFO : LOG_LEVEL_ERROR,
             PSTR("LGT: YLXD01YL PWM %s"), YlxdReady ? "ready, outputs off" : "initialization failed");
      return true;
    case FUNC_PRE_INIT:
      setCTRange(ylxd01yl::kColdMired,ylxd01yl::kWarmMired);
      light_controller.changeCTB(light_state.getCT(),light_state.getBriCT());
      if (YlxdPowerOnGroup >= 0) YlxdSwitchGroup(YlxdPowerOnGroup, false);
      YlxdPowerOnGroup = -1;
      return true;
    case FUNC_SET_CHANNELS: {
      const bool power=YlxdWhitePower();
      if (power && YlxdNightOff) YlxdSwitchGroup(0,false);  // on again before the fade ended
      if (!power) YlxdPending=false;
      else if (YlxdScheduled() && !YlxdWasOn && !YlxdFirstFrame && !YlxdExplicit)
        YlxdSwitchGroup(YlxdScheduledNight(),false);
      if (power) YlxdExplicit=false;
      YlxdWasOn=power;
      YlxdFirstFrame=false;
      const unsigned dimmer=YlxdWhiteDimmer();
      if (Settings->light_scheme == LS_POWER) {
        if (Settings->lamp_night) Settings->lamp_night_dimmer=dimmer;
        else Settings->lamp_day_dimmer=dimmer;
      }
      const unsigned kelvin=YlxdKelvin(light_state.getCT());
      const auto target=ylxd01yl::target(kelvin,power ? dimmer : 0,Settings->lamp_night);
      const uint32_t requested=YlxdTransition>=0 ? uint32_t(YlxdTransition) :
          LightGetFadeSetting() ? LightGetSpeedSetting()*500u : 0;
      const uint32_t duration=(!TasmotaGlobal.skip_light_fade &&
          Light.fade_initialized && Settings->light_scheme == LS_POWER) ? requested : 0;
      const bool finish=!YlxdTransition && YlxdFade.active();  // "transition":0 to the same target
      YlxdTransition=-1;
      const uint32_t now=millis();
      if (finish || !ylxd01yl::equal(YlxdRequest.white,target) ||
          YlxdRequest.white_brightness!=(power?dimmer:0) || YlxdRequest.night!=Settings->lamp_night) {
        YlxdRequest.white=target; YlxdRequest.white_brightness=power?dimmer:0;
        YlxdRequest.night=Settings->lamp_night;
        YlxdFade.set(target,Settings->lamp_night,power?dimmer:0,duration,now);
      }
#ifdef MT7697_LAMP_CEILING4
      uint8_t red,green,blue;
      light_state.getRGB(&red,&green,&blue);
      const unsigned ambient_dimmer=(Light.power & kYlxdAmbientPower) ? light_state.getDimmer(1) : 0;
      const auto ambient=ylxd01yl::ambient(red,green,blue,ambient_dimmer);
      if (!ylxd01yl::equal(YlxdRequest.ambient,ambient) ||
          YlxdRequest.ambient_brightness!=ambient_dimmer) {
        YlxdRequest.ambient=ambient; YlxdRequest.ambient_brightness=ambient_dimmer;
        YlxdAmbientFade.set(ambient,ambient_dimmer,duration,now);
      }
      YlxdAmbientFade.poll(now);
#endif
      YlxdFade.poll(now);
      Light.fade_initialized=true;
      Light.fade_running=YlxdFade.active();
#ifdef MT7697_LAMP_CEILING4
      Light.fade_running=Light.fade_running || YlxdAmbientFade.active();
#endif
      Light.fade_once_enabled=Light.speed_once_enabled=false;
      YlxdApply();
      return true;
    }
    case FUNC_LOOP: {
      YlxdSchedulePoll();
      bool changed=YlxdFade.poll(millis());
      Light.fade_running=YlxdFade.active();
#ifdef MT7697_LAMP_CEILING4
      changed=YlxdAmbientFade.poll(millis()) || changed;
      Light.fade_running=Light.fade_running || YlxdAmbientFade.active();
#endif
      if (changed) YlxdApply();
      if (YlxdNightOff && YlxdTransition<0 && !YlxdFade.active()) YlxdSwitchGroup(0,true);
      YlxdNightLightPublish();
      YlxdDayLightPublish();
      YlxdStatePublish();
      return true;
    }
    case FUNC_COMMAND:
      return DecodeCommand(kYlxdCommands,YlxdCommands);
    case FUNC_WEB_ADD_MAIN_BUTTON:
      WSContentSend_P(PSTR("<p><button onclick=\"la('&ln=0');\">Daylight</button>"
                          "<button onclick=\"la('&ln=1');\">Night light</button></p>"));
      return true;
    case FUNC_WEB_GET_ARG: {
      char value[8];
      WebGetArg(PSTR("ln"),value,sizeof(value));
      if (!strcmp(value,"0") || !strcmp(value,"1")) {
        char command[] = "LampNight 0";
        command[10] = value[0];
        ExecuteWebCommand(command);
      }
      return true;
    }
    case FUNC_ABOUT_TO_RESTART:
      YlxdPending=false;
      if (YlxdNightOff) YlxdSwitchGroup(0,false);
      YlxdFade.off();
      YlxdRequest = YlxdRequests{};
#ifdef MT7697_LAMP_CEILING4
      YlxdAmbientFade.off();
#endif
      Light.fade_running=false;
      if (YlxdReady) YlxdPwm.off();
      return true;
  }
  return false;
}
#endif
