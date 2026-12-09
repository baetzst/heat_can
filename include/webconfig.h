#pragma once

// Web interface for configuration (HTTP basic auth, user "admin").
// Normal mode: served on the station IP.
// Portal mode: additionally opens the AP "logamatic-mqtt-<chipid>" (WPA2, password
// SETUP_AP_PASSWORD) with a captive DNS, used when no WiFi is configured or
// the configured network cannot be reached at boot.

void webconfigBegin(bool portalMode);
void webconfigLoop();
bool webconfigPortalActive();
