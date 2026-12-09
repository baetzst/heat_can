# logamatic-mqtt

[![Build](https://github.com/baetzst/heat_can/actions/workflows/build.yml/badge.svg)](https://github.com/baetzst/heat_can/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/baetzst/heat_can)](https://github.com/baetzst/heat_can/releases/latest)

CAN bus interface firmware for a Buderus Logamatic heating controller.
An ESP8266 (WeMos D1 mini) with an MCP2515 CAN controller gives remote access to the Logamatic ECO-BUS via MQTT.
It is just a wireless CAN interface, no magic here ;)

- Everything is configured in the web interface (WiFi, MQTT, ...), nothing is hard-coded
- Firmware update from the browser, including a one-click update to the latest GitHub release
- Live status page and CAN log, reachable as `http://logamatic.local/`
- Contains the [Arduino CAN library](https://github.com/sandeepmistry/arduino-CAN) as a subtree, patched for the ESP8266

## Table of contents
[Wiring](#wiring) · [Web interface](#web-interface) · [Versioning](#versioning) · [Credits](#credits)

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

## Web interface
Tabs: **Status** (device, network, burner, CAN counters), **Settings**, **Firmware** and **CAN-Log**.
The UI is German or English depending on the browser language. Status and CAN-Log are open, Settings and Firmware need the web password (no user name).

**Settings** (stored in flash, LittleFS `/config.txt`): WiFi SSID/password, hostname, MQTT broker/port/user/password, topic prefix, web password, OTA password. Empty password fields keep the stored value.

**First start / WiFi unreachable:** the device opens an access point `logamatic-mqtt-<chipid>` (WPA2, password `logamatic-setup`).
Connect to it and open `http://192.168.4.1/` (a captive portal redirect is active). The login page shows the default password `admin` as long as it has not been changed.
If a WiFi is already configured but not reachable at boot (e.g. router rebooting), the AP stays up for 5 minutes without a client, then the device reboots and retries.

**Firmware update:** upload the `logamatic_mqtt_<version>.bin` on the Firmware tab. The device reboots after flashing.
PlatformIO `espota` keeps working as well (OTA password, default `Donn1EfBu`; adjust `--auth` in `platformio.ini` if you change it).

**CAN-Log:** shows the most recent CAN frames (RX and TX) live, with pause and filter. Kept in RAM only (last 128 frames), lost on reboot.

## Decoded values and Home Assistant
Besides the raw frames (`<prefix>can/raw/recv`, unchanged), the firmware decodes the Logamatic monitor frames itself and publishes every value as its own retained topic, only when it changes:
`<prefix>data/<Monitor>/<Value>`, e.g. `/heizung/burner/data/Heizkreis_1/Vorlaufisttemperatur`.
Decoded: heating circuits, hot water, boiler, configuration (outdoor temperature, modules), solar, heat quantity.

With **Home Assistant discovery** enabled (default, prefix `homeassistant`) each value is announced as a sensor of the device "logamatic", with unit and device class. Burner (`status/burnerOn`) and burner lockout (`cmd/lockout`, a switch) are announced too. Availability follows `status/connection`. Entities appear when their first value arrives; Home Assistant needs the MQTT integration.
Publishing of decoded values and the Home Assistant discovery are **off by default** (only the raw frames are sent); enable them on the Settings tab (card "MQTT data"), where the raw frames can also be switched off. The tab **Values** shows all decoded values live and works regardless of these settings. The ioBroker script keeps working as long as the raw frames are enabled.

The decoder is a port of [Buderus-Logamatic-for-iobroker](https://github.com/baetzst/Buderus-Logamatic-for-iobroker) (MIT) and therefore of [flyingflo/logamatic](https://github.com/flyingflo/logamatic). Differences: wall-mounted boilers are called `Kessel_1`..`Kessel_8` (the floor-standing one `Kessel`), `Kesselstatus` and `Brennerstatus` are decoded as bit-flag text like in the current ioBroker script, umlauts in names are written as ae/oe/ss (`Aussentemperatur`), the collector temperature (`Kollektortemperatur`, spelled with K) is signed, and the heat-quantity total is unsigned.
`tools/decoder_test` compiles the decoder on a PC and compares it with the ioBroker script (`node ref.js`, `compare.py`).

## Versioning
The version lives in `version.txt` (`MAJOR.MINOR.PATCH`). The build embeds it (plus the git commit) in the firmware, shows it on the Status and Firmware tabs, publishes it retained on `<prefix>status/version` and names the binary `logamatic_mqtt_<version>.bin`.
Release: bump `version.txt`, add a section `## <version> - <date>` to `CHANGELOG.md`, commit, tag `v<version>` and push the tag. GitHub Actions builds the firmware, creates the release with the changelog section as release notes and attaches the `.bin` (the build fails if the tag does not match `version.txt` or the changelog section is missing).

## Credits
- Original project: [flyingflo/heat_can](https://github.com/flyingflo/heat_can) by Florian Achleitner (flyingflo), the base of this firmware (CAN/MQTT gateway for the Logamatic). This repository is a modified version of it with web configuration, firmware update, CAN log and release automation.
- Wiring picture: the part graphics of the WeMos D1 mini and the MCP2515 CAN module are taken from [Fritzing](https://fritzing.org/) (Fritzing parts, (c) Fritzing, licensed [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/)), cropped and combined with wires and labels. The picture `docs/wiring.svg`/`docs/wiring.png` is therefore shared under the same license, CC BY-SA 3.0.
- CAN library: [sandeepmistry/arduino-CAN](https://github.com/sandeepmistry/arduino-CAN) (MIT).

## License
Firmware code: GPL-3.0, see [LICENSE](LICENSE).
