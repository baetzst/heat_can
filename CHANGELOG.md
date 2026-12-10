# Changelog

Release notes live here; the section of the tagged version becomes the text of the GitHub release
(tag `v<version>` must match `version.txt`). Newest version first.

## 1.1.0 - 2026-12-10

### Added (settable parameters, read-only)
- Decodes the configuration frames of all documented parameter groups (see "Einstellbare Parameter Logamatic 4000", 05/2009): heating circuits 1-8 incl. design temperature, heating system and holiday set-back; hot water incl. disinfection, circulation and daily heat-up; boiler; strategy (floor-standing, UBA, FM458); solar; party hours and holiday days of the switching clock channels. Published like the other values, diagnostic in Home Assistant. Value names follow the terms of the Buderus document (names that already existed in the ioBroker script, e.g. `T_Sommer`, `T_Nacht`, `T_Tag`, `Modus`, `T_s`, are kept). Writing parameters and the switching programs are not implemented.

### Changed (GPIO, breaking)
- The burner input / lockout output are now generic optional GPIOs, each switched on or off on the Settings tab (card "GPIO"). Topics renamed: `status/burnerOn` -> `status/in1` (D2), `status/lockout` -> `status/out1` (D4), `cmd/lockout` -> `cmd/out1`. Output semantics are unchanged (`1` = pin LOW). Input 1 and output 1 are enabled by default, so existing wiring keeps working; adapt scripts and delete the old retained topics.
- Added input 2 (D3, `status/in2`) and output 2 (D0, `cmd/out2`, `status/out2`), disabled by default. Home Assistant discovery announces the enabled ones ("Eingang 1/2", "Ausgang 1/2"); the former `burner`/`lockout` entities are gone (delete their retained configs `homeassistant/+/logamatic_<chip>/burner|lockout/config`).
- Status tab has its own "GPIO" card with the enabled pins (disabled pins are not shown).

### Changed
- Renamed from heat-can to **logamatic-mqtt**: default hostname `logamatic` (`http://logamatic.local/`), setup access point `logamatic-mqtt-<chipid>` (open network without WiFi password), binary `logamatic_mqtt_<version>.bin`, `platformio.ini` uploads to `logamatic.local`. A hostname that was already stored keeps its value (change it on the Settings tab). The GitHub repository was renamed to `baetzst/logamatic-mqtt` as well.
- Releases additionally contain a copy named `heat_can_<version>.bin`, so the one-click update of devices running 1.0.x still finds the file. It will be dropped later.

### Changed (setup mode)
- The setup access point has no WiFi password any more (open network). It only exists while the device has no usable WiFi configuration; the web password (default `admin`) still protects Settings and Firmware.

### Added
- Factory reset when the web password is forgotten: press the RST button 5 times in a row (each press within 8 s of the previous restart). Deletes all settings; the login page shows the hint.
- New tab "Values" (Werte) showing all decoded values live, independent of the MQTT settings.
- Settings: switch to turn off the raw frames on MQTT (`can/raw/recv`).
- The Reboot button is also available on the login page of Settings and Firmware (no password needed).
- The firmware decodes the Logamatic monitor frames itself and publishes each value as an individual retained MQTT topic `<prefix>data/<Monitor>/<Value>` (port of the ioBroker script).
- Home Assistant MQTT discovery: all decoded values, the burner state and the burner lockout switch show up automatically as one device. Both features can be switched off on the Settings tab (new card "MQTT data", discovery prefix configurable). Both are **off by default**, only the raw frames are sent, as before.

## 1.0.3 - 2026-12-08

### Fixed
- The browser cached the stylesheet for 24 hours, so layout fixes (such as the smartphone layout from 1.0.2) did not show up after a firmware update. The stylesheet URL now contains the firmware version.

## 1.0.2 - 2026-12-08

### Fixed
- Web interface on narrow screens (smartphone): input fields and values on Status, Settings and login were squeezed to a tiny box at the right edge. They now use the full width below their label.
- The browser cached the stylesheet for 24 hours, so layout fixes (such as the smartphone layout from 1.0.1) did not show up after a firmware update. The stylesheet URL now contains the firmware version.

## 1.0.1 - 2026-12-07

### Fixed
- One-click update on the Firmware tab: the browser could not download release assets from GitHub (the download host sends no CORS headers). The release workflow now also publishes the firmware to the `firmware` branch, from which the browser downloads it (size is checked against the release asset). If that fails, a link for a manual download is shown.

### Changed
- The web interface shows the configured hostname (default `heat-can`) in the header and browser tab title.

### Upgrade notes
- Devices running 1.0.0 still use the old (non-working) one-click path: update them once by uploading `heat_can_1_0_1.bin` on the Firmware tab. From 1.0.1 on, one-click updates work.

## 1.0.0 - 2026-12-07

### Added
- The device announces itself via mDNS as `<hostname>.local` (default hostname `heat-can`, so `http://heat-can.local/`) and advertises its web interface.
- Status page shows the hostname.

### Changed
- Renamed to **heat-can** in the web interface; the setup access point is now `heat-can-<chipid>` (password `heatcan-setup`).
- Default hostname is now `heat-can` (was `ESP-burner`); `platformio.ini` uploads to `heat-can.local`. A hostname that was already stored keeps its value, change it in Settings.

## 0.9.0 - 2026-12-07

First release with a built-in web interface. **No settings are compiled in any more.**

### Added
- Web interface with tabs **Status**, **Settings**, **Firmware** and **CAN-Log** (German or English, following the browser language).
- All settings are configured in the browser and stored in flash: WiFi, hostname, MQTT broker/port/user/password, topic prefix, OTA password and web password.
- Setup access point `heat_can-<chipid>` (password `heatcan-setup`) with captive portal when no WiFi is configured or the network is unreachable at boot.
- Live status page: uptime, free memory, WiFi/IP/signal, MQTT state, burner, lockout, CAN frame counters and CAN error registers, updated every second.
- Firmware update from the browser (Firmware tab) with progress bar.
- Check for newer GitHub releases on the Firmware tab with one-click install.
- CAN-Log tab: live view of the last 128 CAN frames (RX/TX) with pause and filter, kept in RAM only.
- Versioning via `version.txt`: shown in the UI, published retained on `<prefix>status/version`, binary named `heat_can_<version>.bin`.
- GitHub Actions: builds on every push (current and older ESP8266 core) and attaches the firmware to each release.

### Fixed
- Garbage on MQTT after a WiFi loss (e.g. router reboot): an incomplete publish now drops the connection and the MQTT session is reset on WiFi disconnect.
- Received CAN DLC is clamped to 8 bytes; buffer handling fixed in the CAN send and error-register code.

### Changed
- The web interface is protected by a password (no user name) for Settings and Firmware; Status and CAN-Log are open. The default password `admin` is shown on the login page until it is changed.
- CAN bitrate is fixed at 50 kbit/s.

### Upgrade notes
- Settings from the old firmware are not migrated. After the first flash the device starts the setup access point; connect to it, open `http://192.168.4.1/` and enter your WiFi and MQTT settings once. They survive all later updates.
- The OTA password defaults to the previous value, so `pio run -t upload` (espota) keeps working for the first flash.

### Installation
Download `heat_can_<version>.bin` from the release assets and flash it with PlatformIO/espota, or upload it on the Firmware tab of a device that already runs this firmware.
