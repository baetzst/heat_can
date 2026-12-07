# heat_can
CAN bus interface firmware for my Logamatic heating.
This is the firmware of an ESP8266 board with a MCP2515 CAN controller.
It's purpose is to access the CAN bus of a Logamatic heating controller remotely via MQTT.
It's just a wireless CAN interface, no magic here ;)
It contains the [Arduino CAN library](https://github.com/sandeepmistry/arduino-CAN) as a subtree, because it required some patches for my ESP8266 setup.

## Web interface
Tabs: **Status** (device, network, burner, CAN counters), **Settings**, **Firmware** and **CAN-Log**.
The UI is German or English depending on the browser language. Status and CAN-Log are open, Settings and Firmware need the web password (no user name).

**Settings** (stored in flash, LittleFS `/config.txt`): WiFi SSID/password, hostname, MQTT broker/port/user/password, topic prefix, web password, OTA password. Empty password fields keep the stored value.

**First start / WiFi unreachable:** the device opens an access point `heat_can-<chipid>` (WPA2, password `heatcan-setup`).
Connect to it and open `http://192.168.4.1/` (a captive portal redirect is active). The login page shows the default password `admin` as long as it has not been changed.
If a WiFi is already configured but not reachable at boot (e.g. router rebooting), the AP stays up for 5 minutes without a client, then the device reboots and retries.

**Firmware update:** upload the `heat_can_<version>.bin` on the Firmware tab. The device reboots after flashing.
PlatformIO `espota` keeps working as well (OTA password, default `Donn1EfBu`; adjust `--auth` in `platformio.ini` if you change it).

**CAN-Log:** shows the most recent CAN frames (RX and TX) live, with pause and filter. Kept in RAM only (last 128 frames), lost on reboot.

## Versioning
The version lives in `version.txt` (`MAJOR.MINOR.PATCH`). The build embeds it (plus the git commit) in the firmware, shows it on the Status and Firmware tabs, publishes it retained on `<prefix>status/version` and names the binary `heat_can_<version>.bin`.
Release: bump `version.txt`, add a section `## <version> - <date>` to `CHANGELOG.md`, commit, tag `v<version>` and push the tag. GitHub Actions builds the firmware, creates the release with the changelog section as release notes and attaches the `.bin` (the build fails if the tag does not match `version.txt` or the changelog section is missing).

## Pinout
| MCP2515 | ESP8266 |
| :--- | :---- |
| INT | D1 (GPIO5) |
| SCK | D5 (GPIO14) |
| SI | D7 (GPIO13) |
| SO | D6 (GPIO12) |
| CS | D8 (GPIO15) |
| GND | GND |
| VCC | 3V3 |

| Eco-Bus | Function |
| :--- | :---- |
| 1 | GND (cable shield) |
| 2 | CanL |
| 3 | CanH |
