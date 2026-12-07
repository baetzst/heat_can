# heat_can
CAN bus interface firmware for my Logamatic heating.
This is the firmware of an ESP8266 board with a MCP2515 CAN controller.
It's purpose is to access the CAN bus of a Logamatic heating controller remotely via MQTT.
It's just a wireless CAN interface, no magic here ;)
It contains the [Arduino CAN library](https://github.com/sandeepmistry/arduino-CAN) as a subtree, because it required some patches for my ESP8266 setup.

## Configuration
There are no hardcoded settings any more. Everything is edited in a web interface and stored in flash (LittleFS, `/config.txt`):
WiFi SSID/password, hostname, MQTT broker/port/user/password, topic prefix, OTA password and web password.

**First start / WiFi unreachable:** the device opens an access point `heat_can-<chipid>` (WPA2, password `heatcan-setup`).
Connect to it, open `http://192.168.4.1/` (a captive portal redirect is active) and enter your settings.
If a WiFi is already configured but not reachable at boot (e.g. router rebooting), the AP stays up for 5 minutes without a client, then the device reboots and retries.

**Normal operation:** open `http://<hostname or IP>/`.
Login with the web password only (no user name). The default password `admin` is shown on the login page as long as it has not been changed. Empty password fields keep the stored value.

**CAN log:** `/log` shows the most recent CAN frames (RX and TX) live, with pause and filter. Kept in RAM only (last 128 frames), lost on reboot.

**Firmware update:** `http://<device>/update` (link on the config page) accepts the `.pio/build/nodemcuv2/firmware.bin` from `pio run`. The device reboots after flashing. (ArduinoOTA via PlatformIO `espota` keeps working with the OTA password; default `Donn1EfBu`, adjust `--auth` in `platformio.ini` if you change it.)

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
