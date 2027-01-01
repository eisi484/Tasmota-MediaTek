# Tasmota for Yeelight Ceiling lamps (MediaTek MT7697N)

Run [Tasmota](https://github.com/arendst/Tasmota) natively on the original Wi-Fi chip
of Yeelight ceiling lamps: local control over MQTT, HTTP and Home Assistant, without
the Xiaomi cloud and without replacing any hardware.

Based on **Tasmota 16.1.0**. This is an experimental fork of
[DOCaCola/Tasmota-MediaTek](https://github.com/DOCaCola/Tasmota-MediaTek), which created
the MT7697N port for the YLXD01YL, and not an official Tasmota target.

## Supported lamps

| Lamp | Model ID | Build option | First installation | Tested in this fork |
| --- | --- | --- | --- | --- |
| Ceiling 3 (YLXD04YL, Jiaoyue 450) | `yeelink.light.ceiling3` | `--lamp ceiling3` | Wi-Fi | yes, one lamp |
| Ceiling 4 (YLXD02YL, Jiaoyue 650) | `yeelink.light.ceiling4` | `--lamp ceiling4` | Wi-Fi | yes, one lamp |
| Ceiling 1 (YLXD01YL) | `yeelink.light.ceiling1` | `--lamp ylxd01yl` (default) | Wi-Fi | not by this fork's author, see [Status](#status-and-limits) |

Other lamps and other MediaTek boards are not supported.

## Features

- **Main light** with brightness and colour temperature (2700–6500 K), using the
  calibration of the stock firmware.
- **Night light** as a separate dimmable light.
- **Ambient light** of the Ceiling 4 as its own RGB light.
- **Home Assistant** discovery.
- **Behaviour after a power cut**: start as main light, last used light, night light
  or by [time of day](ports/mt7697n/LAMP.md).
- **Wi-Fi recovery** in steps, with a watchdog and a restart as the last resort. The lamp
  also notices a connection that still looks fine but no longer carries data.
- **Stays reachable** under many short connections, which used to fill the network memory
  of the SDK until the lamp stopped answering.
- **Static IP address** that falls back to DHCP if its gateway does not answer.
- Web interface, MQTT, NTP time and firmware updates over the local network.
- BLE handheld remote: one remote paired by DOCaCola on the YLXD01YL, not tested on
  the Ceiling 3 and 4. Bluetooth stays off until a remote is paired.

## Getting started

There are **no ready-made firmware files**. The firmware contains prebuilt MediaTek
libraries, and the license of ten SDK-derived source files is not clarified, see
[THIRD_PARTY.md](ports/mt7697n/THIRD_PARTY.md). You build it yourself instead, which takes
one command on Linux.

1. **Build the firmware** for your lamp. On Linux x86_64 with Git, g++ and Python 3.12 or
   newer:

   ```sh
   git clone https://github.com/eisi484/Tasmota-MediaTek.git yeelight/Tasmota-MediaTek
   cd yeelight/Tasmota-MediaTek
   ports/mt7697n/build.sh ceiling3    # or ceiling4, ylxd01yl
   ```

   It downloads the SDK and compilers into the `yeelight` folder, builds the update package
   and runs the tests. For Windows x64 see the [build guide](ports/mt7697n/README.md).
2. **Install it for the first time.** All three lamps can be converted
   [over Wi-Fi](ports/mt7697n/INSTALLATION.md#conversion-over-wi-fi) without opening them,
   using the separate project
   [yeelight-mt7697-tasmota-migration](https://github.com/eisi484/yeelight-mt7697-tasmota-migration).
   It requires a certain stock firmware version for each lamp.
3. **Set up Wi-Fi.** Without saved credentials the lamp opens its own access point with
   the usual Tasmota setup page.
4. **Set up MQTT** in the web interface under *Configuration*.

> [!WARNING]
> The first installation replaces the bootloader. If it fails or the power is cut at the
> wrong moment, the lamp may need to be recovered with a serial adapter or flash
> programmer. There is no scripted way back to the stock firmware. Read the
> [installation notes](ports/mt7697n/INSTALLATION.md) first, and keep the flash backup that the
> Ceiling 3/4 route creates. The Ceiling 1 route makes no backup.
> Tasmota binaries for ESP8266/ESP32 and the Tasmota web installer do not work here.

### Updating a converted lamp

Serve the update package for **your lamp model** from a web server in your local network
and enter in the Tasmota console:

```text
OtaUrl http://192.0.2.10:8000/tasmota-ota-ceiling3.bin
Upgrade 1
```

The URL must use plain HTTP and a numeric IPv4 address. Settings are kept. Keep the lamp
powered for the whole update, which takes about a minute, and make sure that no
automation or wall switch cuts the power.

## Home Assistant

With MQTT configured, the lamp is discovered automatically:

| Light | Integration |
| --- | --- |
| Main light (brightness, colour temperature) | MQTT |
| Night light (brightness) | MQTT |
| Ambient light, Ceiling 4 only (RGB) | Tasmota |

The Tasmota integration also creates a white light that covers main and night light
together. Disable it in Home Assistant to avoid a duplicate.

The device page also offers the behaviour after a power cut (`LampPowerOnMode`), the night
light hours, a restart button and a counter of connections that went silent. Transitions in
scenes and automations work for the main and night light. The names are English; set the
`LAMP_NAME_...` defines in `user_config_override.h` and build with `--config-override` to
change them.

`SetOption19 1` removes the discovery, but only until the next restart.

## Lamp commands

These work in addition to the normal Tasmota commands such as `Power`, `Dimmer` and `CT`.

| Command | Values | Effect |
| --- | --- | --- |
| `LampNight` | `0`, `1` | Select main light or night light |
| `LampDayLight` | `ON`, `OFF`, `0..100`, JSON | Main light as its own light |
| `LampNightLight` | `ON`, `OFF`, `0..100`, JSON | Night light as its own light |
| `LampPowerOnMode` | `0` to `4` | After a power cut: main light, last used, night light, by time (3), by season (4) |
| `LampNightStart`, `LampNightEnd` | `22:00`, `06:00` | Night light hours for `LampPowerOnMode 3` |
| `LampStatus` | – | Brightness values and PWM diagnostics |
| `WifiStatus` | – | Wi-Fi state and details of the last outage |
| `IPAddress1` to `IPAddress5` | address | Static address, gateway, subnet mask, DNS 1 and 2; used after a restart. `IPAddress1 0.0.0.0` returns to DHCP |

The HTTP API (`/cm?cmnd=...`) answers only requests with a matching `Referer` header,
for example `Referer: http://192.0.2.20/`. The slash after the address is required.
`SetOption128 1` allows requests without it.

## Status and limits

Every push runs the port's code with simulated hardware on GitHub. Every firmware build also
runs parts of the finished ARM code in an emulator, including the SDK's network stack against
a simulated router with wrong addresses and outages. This does not replace tests on a lamp.

Tasmota 16.1.0 runs on one Ceiling 3 and one Ceiling 4. Checked on both: update from
15.6.0.1 with all settings kept, main and night light, Ceiling 4 ambient light, web
interface, Wi-Fi, NTP, MQTT and control from Home Assistant. The YLXD01YL build passes
the automated tests. DOCaCola runs the port on that lamp, and a contributor converted two of
them over Wi-Fi, but 16.1.0 has not been reported on one yet.

- Wi-Fi recovery was developed on a Ceiling 3 with 15.6.0.1. Some cases are untested on
  hardware, see [Wi-Fi outages](ports/mt7697n/POWER_AND_MQTT.md#wi-fi-outages).
- Not included: MQTT TLS, HTTPS updates, WPA3, rules, timers, GPIO templates, firmware
  upload and settings restore in the web interface.
- Updates are checked for corruption but not signed. Use the lamp only in a trusted
  network, see [SECURITY.md](SECURITY.md).

## Documentation

- [Building and testing](ports/mt7697n/README.md)
- [Installation, flash layout and updates](ports/mt7697n/INSTALLATION.md)
- [Power-on behaviour, MQTT, Home Assistant and Wi-Fi outages](ports/mt7697n/POWER_AND_MQTT.md)
- [Light control and calibration](ports/mt7697n/LAMP.md)
- [BLE remote](ports/mt7697n/REMOTE.md)
- [Diagnostics](ports/mt7697n/DIAGNOSTICS.md)
- [Contributing](CONTRIBUTING.md)

## Relationship to upstream and license

`main` contains everything from this fork. Most changes are also offered to DOCaCola as
separate [pull requests](https://github.com/DOCaCola/Tasmota-MediaTek/pulls?q=is%3Apr+author%3Aeisi484);
the `mt7697n/*` branches belong to them. Please report problems with these lamps here and
not to the Tasmota project.

Some features come from
[plantoschka's fork](https://github.com/plantoschka/Tasmota-MediaTek) and were adapted here:
choosing main or night light by time or season, faster update downloads, and keeping
Bluetooth off until a remote is paired. The ideas for the static IP address and the faster
NTP retry also come from there.

The port started from Tasmota commit `8a7e815f6de5ad3822e9f28dd06f72d442e90c6c`
(15.6.0.1) and has since been merged with the release 16.1.0. Upstream history and
attribution are retained. The [original Tasmota README](README.upstream.md) and the ESP
build files remain for reference and do not describe this port.

Tasmota's [GPL-3.0 license](LICENSE.txt) is unchanged. MediaTek SDK binaries are
downloaded separately and are not part of this repository.
[THIRD_PARTY.md](ports/mt7697n/THIRD_PARTY.md) lists the sources, including ten
SDK-derived files whose license is not clarified.
