# logamatic-mqtt

[![Build](https://github.com/baetzst/logamatic-mqtt/actions/workflows/build.yml/badge.svg)](https://github.com/baetzst/logamatic-mqtt/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/baetzst/logamatic-mqtt)](https://github.com/baetzst/logamatic-mqtt/releases/latest)

ECO-BUS interface firmware for a Buderus Logamatic 4000 heating controller.
An ESP8266 (WeMos D1 mini) with an MCP2515 CAN controller gives remote access to the Logamatic ECO-BUS via MQTT:
it sends every CAN frame as raw MQTT message, can send frames, and can decode the monitor values itself and announce them to Home Assistant.

- Everything is configured in the web interface (WiFi, MQTT, ...), nothing is hard-coded
- Web interface at `http://logamatic.local/`: status, decoded values, CAN log, settings, firmware
- Firmware update from the browser, including a one-click update to the latest GitHub release
- Optional: decoded values as individual MQTT topics and Home Assistant discovery
- Contains the [Arduino CAN library](https://github.com/sandeepmistry/arduino-CAN) as a subtree, patched for the ESP8266

## Table of contents
[Wiring](#wiring) · [Installation](#installation) · [Web interface](#web-interface) · [MQTT topics](#mqtt-topics) · [Decoded values and Home Assistant](#decoded-values-and-home-assistant) · [Versioning](#versioning) · [Credits](#credits)

## Wiring
![Wiring WeMos D1 mini - MCP2515 - ECO-BUS](docs/wiring.svg)

| MCP2515 | ESP8266 |
| :--- | :---- |
| INT | D1 (GPIO5) |
| SCK | D5 (GPIO14) |
| SI | D7 (GPIO13) |
| SO | D6 (GPIO12) |
| CS | D8 (GPIO15) |
| GND | GND |
| VCC | 3V3 |

| ECO-BUS | Function |
| :--- | :---- |
| 1 | GND (cable shield) |
| 2 | CanL |
| 3 | CanH |

The MCP2515 module needs the 8 MHz crystal (`setClockFrequency(8E6)` in the code). The CAN bitrate is fixed at 50 kbit/s.

Four optional GPIOs (not in the picture), each enabled separately on the Settings tab (card "GPIO"; defaults: input 1 and output 1 on, the rest off):

| Name | Pin | Function |
|---|---|---|
| Input 1 | D2 (GPIO4) | pull-up input, `1` = pulled to GND (originally the burner state), `status/in1` |
| Input 2 | D3 (GPIO0) | like input 1, `status/in2`. GPIO0 is the boot pin: do not hold it at GND while powering up (flash mode) |
| Output 1 | D4 (GPIO2) | idle HIGH, `cmd/out1` = `1` drives it LOW (originally the burner lockout), state on `status/out1` |
| Output 2 | D0 (GPIO16) | like output 1, `cmd/out2`, `status/out2` |

## Installation
First flash over USB or OTA with [PlatformIO](https://platformio.org/) (`pio run -t upload`; `platformio.ini` uploads to `logamatic.local` via OTA, set `upload_port` to the serial port for the first USB flash), or upload a `logamatic_mqtt_<version>.bin` from the [releases](https://github.com/baetzst/logamatic-mqtt/releases) on the Firmware tab of a device that already runs this firmware.
After the first flash the device opens its setup access point (see below); enter WiFi and MQTT settings once, they survive all later updates.

## Web interface
Tabs: **Status** (device, network, MQTT, GPIO states, CAN counters, live), **Values** (decoded values, live), **Settings**, **Firmware** and **CAN-Log**.
The UI is German or English depending on the browser language. Status, Values and CAN-Log are open, Settings and Firmware need the web password (no user name). The login page also offers a **Reboot** button that works without a password.

**Settings** (stored in flash, LittleFS `/config.txt`; empty password fields keep the stored value):
- WiFi: SSID, password (or open network), hostname (also the MQTT client id and the mDNS name `<hostname>.local`)
- MQTT: broker, port, user, password, topic prefix (default `/heizung/burner/`)
- MQTT data: raw frames on/off (default on), decoded values on/off (default off), Home Assistant discovery on/off (default off) and its prefix (default `homeassistant`)
- Security: web password (default `admin`, shown on the login page until changed), OTA password

**Forgot the password / factory reset:** press the RST button of the board 5 times in a row, each press within 8 seconds of the previous restart (counted in RTC memory, so it only works with the button, not with a power cycle or a software reboot). All settings are deleted, the device restarts in setup mode and the web password is `admin` again. The login page shows this hint.

**First start / WiFi unreachable:** the device opens an access point `logamatic-mqtt-<chipid>` (open network, no WiFi password).
Connect to it and open `http://192.168.4.1/` (a captive portal redirect is active). The login page shows the default password `admin` as long as it has not been changed.
If a WiFi is already configured but not reachable at boot (e.g. router rebooting), the AP stays up for 5 minutes without a client, then the device reboots and retries.

**Firmware:** the tab shows the running and the latest GitHub release and offers a one-click update; alternatively upload a `logamatic_mqtt_<version>.bin`. The device reboots after flashing.
PlatformIO `espota` keeps working as well (OTA password, default `Donn1EfBu`; adjust `--auth` in `platformio.ini` if you change it).

**CAN-Log:** shows the most recent CAN frames (RX and TX) live, with pause and filter. Kept in RAM only (last 128 frames), lost on reboot.

## MQTT topics
All topics start with the configured prefix (`<prefix>`, default `/heizung/burner/`).

| Topic | Direction | Content |
| :--- | :--- | :--- |
| `can/raw/recv/` | out | every received CAN frame as `rtr;id;b0 b1 .. b7` (hex), only if raw frames are enabled |
| `can/raw/send` | in | send a frame, same format: `0;<id>; <b0> .. <b7>` (always 8 bytes) |
| `can/err`, `can/error/write`, `can/dbg` | out | invalid send payload, CAN write failed, CAN write succeeded |
| `can/error/regs` | out | MCP2515 error counters (`EFLG`, `TEC`, `REC`, overflows), retained, on change |
| `data/<Monitor>/<Value>` | out | decoded values, retained, on change (optional, see below) |
| `status/connection` | out | `Online, HELLO` / last will `Offline` (retained) |
| `status/version` | out | firmware version (retained) |
| `status/in1`, `status/in2` | out | optional GPIO inputs, `1` = pin pulled to GND, retained, on change |
| `status/out1`, `cmd/out1`, `status/out2`, `cmd/out2` | out / in | optional GPIO outputs: state / command `1` = pin LOW, anything else = HIGH |
| `ping` | out | RSSI, BSSID and loop statistics every 10 s |

## Decoded values and Home Assistant
Besides the raw frames the firmware decodes the Logamatic monitor frames itself (always, the **Values** tab shows the result). With **Publish decoded values** enabled every value is also published as its own retained topic, only when it changes:
`<prefix>data/<Monitor>/<Value>`, e.g. `/heizung/burner/data/Heizkreis_1/Vorlaufisttemperatur`.
Decoded: heating circuits, hot water, boiler, configuration (outdoor temperature, modules), solar, heat quantity.

**Settable parameters (read-only).** The controller's configuration frames are decoded as well, based on Buderus' "Einstellbare Parameter Logamatic 4000" (05/2009, [docs/](docs/)): heating circuits 1-8 (summer/winter threshold, night/day temperature, mode, design temperature, heating system, holiday set-back), hot water (disinfection, set temperature, mode, circulation, daily heat-up), boiler (flue gas limit, load limit, boiler curve, burner output, linearisation), strategy (`Strategie`, `Strategie_UBA`, `Strategie_FM458`), solar and the party hours / holiday days of the switching clock channels (`Schaltuhr_1`..`Schaltuhr_10`). They appear under the same `data/<Monitor>/<Value>` topics and are marked as diagnostic in Home Assistant. The controller only sends these frames when somebody requests them (the firmware does not), so the values show up only if another device on the bus asks for them. Changing parameters is not implemented. The switching programs themselves are not decoded.

With **Home Assistant discovery** enabled (needs the decoded values, prefix `homeassistant`) each value is announced as a sensor of the device "logamatic", with unit and device class. The enabled GPIOs are announced too (inputs as binary sensors "Eingang 1/2", outputs as switches "Ausgang 1/2"). Availability follows `status/connection`. Entities appear when their first value arrives; Home Assistant needs the MQTT integration.
Both options are **off by default** (only the raw frames are sent); enable them on the Settings tab (card "MQTT data"), where the raw frames can also be switched off. The ioBroker script keeps working as long as the raw frames are enabled.

The decoder is a port of [Buderus-Logamatic-for-iobroker](https://github.com/baetzst/Buderus-Logamatic-for-iobroker) (MIT) and therefore of [flyingflo/logamatic](https://github.com/flyingflo/logamatic). Differences: wall-mounted boilers are called `Kessel_1`..`Kessel_8` (the floor-standing one `Kessel`), `Kesselstatus` and `Brennerstatus` are decoded as bit-flag text like in the current ioBroker script, umlauts in names are written as ae/oe/ss (`Aussentemperatur`), the collector temperature (`Kollektortemperatur`, spelled with K) is signed, and the heat-quantity total is unsigned.
`tools/decoder_test` compiles the decoder on a PC and compares it with the ioBroker script (`node ref.js`, `compare.py`).

## Versioning
The version lives in `version.txt` (`MAJOR.MINOR.PATCH`) and is raised with every change, so each build can be told apart. The build embeds it (plus the git commit) in the firmware, shows it on the Status and Firmware tabs, publishes it retained on `<prefix>status/version` and names the binary `logamatic_mqtt_<version>.bin`.
Test builds are numbered `<version>-beta<N>` (e.g. `1.1.0-beta2`); a tag with a `-` creates a GitHub *pre-release*, which the one-click update never offers, and a beta counts as older than the final release of the same number.
Release: add a section `## <version> - <date>` to `CHANGELOG.md`, commit, tag `v<version>` and push the tag. GitHub Actions builds the firmware (against the current and an older ESP8266 core), creates the release with the changelog section as release notes and attaches the `.bin` (the build fails if the tag does not match `version.txt` or the changelog section is missing). The binary is also published on the branch `firmware`, which the in-browser update downloads from (release assets cannot be fetched by browsers). Releases additionally contain a copy named `heat_can_<version>.bin` so that devices running 1.0.x can still update with one click.

## Credits
- Original project: [flyingflo/heat_can](https://github.com/flyingflo/heat_can) by Florian Achleitner (flyingflo), the base of this firmware (CAN/MQTT gateway for the Logamatic). This repository is a modified version of it with web configuration, firmware update, CAN log and release automation.
- Wiring picture: the part graphics of the WeMos D1 mini and the MCP2515 CAN module are taken from [Fritzing](https://fritzing.org/) (Fritzing parts, (c) Fritzing, licensed [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/)), cropped and combined with wires and labels. The picture `docs/wiring.svg`/`docs/wiring.png` is therefore shared under the same license, CC BY-SA 3.0.
- CAN library: [sandeepmistry/arduino-CAN](https://github.com/sandeepmistry/arduino-CAN) (MIT).

## License
Firmware code: GPL-3.0, see [LICENSE](LICENSE).
