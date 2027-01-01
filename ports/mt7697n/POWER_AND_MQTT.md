# Light startup and MQTT

The native port uses Tasmota's existing `PowerOnState`, `SetOption0` and
`SaveData` settings. The light driver does not replace the common startup
policy. `PowerOnState 1` means on after cold power restoration; with
`SetOption0 1`, ordinary software restarts/OTA restore the prior power state.
`PowerOnState 3` restores saved power after both kinds of startup.

Brightness, CT, LampNight and separate day/night dimmers use Tasmota settings.
SetOption0 controls power memory only. SaveData controls periodic saving;
fades can postpone the write. A software restart saves through the normal
Tasmota restart path.

## MT7697 reset classification

The SDK whole-chip reset can clear the watchdog cause before application
startup. A 16-byte NOLOAD region at SRAM address 0x2003FFF0 holds a versioned
session/restart marker with complementary words. The linker excludes it from
the stack and startup clearing. There are no added flash or eFuse writes.

- No valid retained session: power-on.
- Retained requested-restart marker: software restart; immediately consumed.
- Retained running session without a watchdog cause: unknown warm reset.
- Hardware watchdog/software cause takes precedence.

Application/SDK emulation validates startup memory handling and policy, but
hardware warm-restart and fully discharged cold-boot validation are also required.
The first boot of this feature initializes the marker; it cannot infer the
previous firmware's restart intent.

The reserved-SRAM build has passed a hardware software-restart test with
PowerOnState 1 / SetOption0 1 and saved power OFF: it reported Software reset and
remained off. Fully discharged cold-boot validation is still pending.

## MQTT interface

MQTT is the standard Tasmota client and command dispatcher over plain TCP.
Configure MqttHost, MqttPort, MqttUser/MqttPassword if required, and SetOption3 1.
This build does not include MQTT TLS or rules. Home Assistant discovery is
described below; manual MQTT light configuration can use the normal topics.

With default FullTopic and Topic `ylxd01yl`:

| Publish topic | Payload | Effect |
| --- | --- | --- |
| `cmnd/ylxd01yl/Power` | `ON`, `OFF`, `TOGGLE` | Selected group power |
| `cmnd/ylxd01yl/Dimmer` | `0..100` | Active group's brightness |
| `cmnd/ylxd01yl/CT` | `153..370` | Daylight CCT in mired |
| `cmnd/ylxd01yl/LampNight` | `0` or `1` | Select daylight/night, retain power |
| `cmnd/ylxd01yl/LampNightLight` | `{"state":"ON","brightness":40}`, `ON`, `OFF`, `0..100` | Night LED as its own light |
| `cmnd/ylxd01yl/LampDayLight` | `{"state":"ON","brightness":40,"color_temp":4000}`, `ON`, `OFF`, `0..100` | Main LEDs as their own light (Kelvin) |
| `cmnd/ylxd01yl/LampPowerOnMode` | `0` to `4` | After a power cut: daylight (0), last group (1), night LED (2) or by time (3, 4), see [LAMP.md](LAMP.md) |
| `cmnd/ylxd01yl/LampNightStart`, `LampNightEnd` | `22:00`, `06:00` | Local times for LampPowerOnMode 3 |
| `cmnd/ylxd01yl/State` | empty | Read current light/network state |
| `cmnd/ylxd01yl/LampStatus` | empty | Group dimmers and PWM diagnostics |
| `cmnd/ylxd01yl/Backlog` | `LampNight 1; Dimmer 7; Power ON` | Ordered commands |

Night CT has no effect on the dedicated night LED. LampNight restores the
chosen group's independent dimmer. Standard SetOption20 controls whether
Dimmer/CT commands turn on an off light; LampNight selection itself does not.

Command replies normally use `stat/ylxd01yl/RESULT`; power also has its
standard POWER response. `tele/ylxd01yl/STATE` carries Power, Dimmer, CT
and LampNight. SetOption59 1 publishes STATE on light/power changes, including
LampNight changes. Periodic telemetry follows TelePeriod; availability uses
`tele/ylxd01yl/LWT`.

Use non-retained command messages for normal control. Retained commands replay
on reconnect and can immediately override the local boot decision.

Hardware tests with a temporary local broker verified these controls, state and
availability messages, separate dimmer restoration, SetOption20, and night PWM
readback. Original broker and light settings were restored after the test.

## Home Assistant discovery and NTP (hardware-verified 2026-12-14)

`USE_TASMOTA_DISCOVERY` is enabled in `tasmota_configurations_mt7697.h`; Home Assistant's
Tasmota integration creates the light with brightness and CT. The night LED is not a
Tasmota light channel, so with `USE_YLXD01YL_LIGHT` the discovery driver also publishes a
retained Home Assistant MQTT light (JSON schema, brightness only) at
`homeassistant/light/<MAC>_nightlight/config`, joined to the device by its MAC connection.
It sends `LampNightLight`: ON selects the night LED, applies the brightness if given and
powers the white group; OFF powers it off and selects daylight again. The state is
published retained to `stat/<topic>/NIGHTLIGHT` on every change and after rediscovery. The
night LED has one channel, so there is no colour temperature. Discovery also clears the
switch `homeassistant/switch/<MAC>_lampnight/config` of earlier builds.

The Tasmota light shows the white group as on while the night LED is selected. Discovery
therefore also announces the main LEDs as their own MQTT light,
`homeassistant/light/<MAC>_daylight/config` (JSON schema, brightness and colour temperature
in Kelvin, 2700–6500 K), sending `LampDayLight` and reading retained
`stat/<topic>/DAYLIGHT`. It is on only while daylight is selected and powered, so the main
and night lights are mutually exclusive in Home Assistant; disable the Tasmota white light
there to avoid a duplicate. `SetOption19 1` clears all of these entities together with the
Tasmota discovery message; Tasmota resets it to 0 at the next restart.

Both lights accept `"transition"` in seconds (up to one hour) for a single change, also with
`Fade 0`; transitions shorter than 300 ms take 300 ms, 0 is immediate and also ends a
running fade. When the night LED fades out this way, daylight is selected only after the
fade. Flash is announced as unsupported.

Further entities of the device: select `_poweronmode` (`LampPowerOnMode`), texts `_nightstart`
and `_nightend` (`LampNightStart`, `LampNightEnd`), button `_restart` and the diagnostic sensor
`_silences` (`Silences` of `WifiStatus`, since the last restart). Their state is published
retained to `stat/<topic>/LAMPSTATE` on every change.

The LinkIt BSP `WiFiUDP::remotePort()` returns `sin_port` in network byte order. The NTP
client converts it (`NativeUdpPortFromWire`) before checking for source port 123; before
this fix every reply was discarded and the clock stayed at 1970.

While the lamp does not know the time, a failed NTP request is repeated after 2, 5 and 15
seconds, then once a minute, and at once after a reconnect. `LampPowerOnMode` 3 and 4 show the
night light until then.

## Static IP address

Set `IPAddress2` (gateway), `IPAddress3` (subnet mask), `IPAddress4` and `IPAddress5` (DNS),
then `IPAddress1` (the lamp), and restart. Reserve the address in the router. With DHCP the
others already show the values of the current network. `IPAddress1 0.0.0.0` returns to DHCP.

The lamp has no button to undo a wrong address, so it uses DHCP instead if the gateway is
missing or outside the subnet, or if it does not answer within 30 seconds of joining the
network. The settings stay unchanged, and the next association tries them again.
`StaticFallbacks` in `WifiStatus` counts this. An address that another device already uses is
not detected.

## Wi-Fi scans

The Wi-Fi page and `WifiScan 1` scan only in the setup AP or while the lamp is offline. Over
a working connection the page just shows the form and the command answers `Not while
connected`: on a Ceiling 3 such a scan cut the connection in four of six attempts, and the
lamp was back only after its power had been switched off and on. The cause is not known yet.

## Wi-Fi outages

The light stays as it is during an outage; a restart switches it off for about a second.
Reconnection escalates:

1. For two minutes the SDK reconnects on its own, undisturbed.
2. Then one step per minute, repeating: reload the Wi-Fi settings, switch the radio off
   and on, disconnect and start the station again.
3. As a last resort the lamp restarts after 10 minutes offline while the light is off, or
   after 15 minutes while it is on. With `SetOption0 1` the power state is restored.

While offline the lamp asks the radio processor every 20 seconds whether it still answers.
After two missed answers no other radio command is sent, because the SDK can block on them
forever. The lamp then restarts one minute into the outage, or after five minutes if it was
never online since boot. If that restart blocks, the supervisor completes it after ten
seconds and the reason reads `Watchdog`. If the radio still answers, for example while the
router is only switched off, this quick restart is not used; that case has not been tested
on hardware yet.

The SDK can keep reporting a connection while no traffic passes; a scan left a Ceiling 3 in
such a state for more than 17 minutes. The lamp therefore counts frames addressed to it. After
ten seconds without any it sends an ARP request to the gateway every ten seconds. After 60
seconds and four unanswered requests it counts as offline and the steps above apply; one
received frame ends this. `Silences` in `WifiStatus` counts these cases since boot. On a
Ceiling 3 cut off by a scan, the radio did not answer either and the lamp restarted itself;
it was online again about two minutes after the scan.

Independently, a supervisor restarts the lamp when the main loop stops for 60 seconds, and
the 30-second hardware watchdog covers a stopped scheduler. Both report the restart reason
`Watchdog`. The hardware watchdog is switched off before every planned restart, so it cannot
interrupt the bootloader while it installs an update.

If the lamp was online since boot, its credentials are known to work and the setup AP does
not open. Otherwise the setup AP opens once after about three minutes; its three-minute
timeout returns to the saved network without a restart. A setup AP opened on request still
ends with a restart. A failed radio stop is retried instead of leaving the station in a
fault state until the next power cycle.

`WifiStatus` shows the station state and, for the last outage, its duration, the step that
was active at the end (0 wait, 1 reload, 2 radio, 3 reconnect), the tries per step and the
SDK results. `Recovered` ended without a restart. `Restarted` ended with the last-resort
restart; it is kept in 64 bytes of retained SRAM at 0x2003FFB0 until power is removed.

`Unanswered` counts missed answers of the radio processor. `RadioInit` is the time in
milliseconds that the radio needed to start. If it takes longer than 15 seconds the lamp
restarts once more; after that the regular 60-second limit applies. This second restart was
needed on a Ceiling 3 after the radio had stopped answering.

On a Ceiling 3, rejecting the lamp at the router for about a minute made the radio stop
reporting events. None of the steps above restored it, and one attempt blocked the main loop
until power was removed. A restart restored the connection. Losing the link without being
rejected recovered with a settings reload within about ten seconds.
