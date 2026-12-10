#pragma once

// Web interface for configuration (login with the web password, no user name).
// Normal mode: served on the station IP.
// Portal mode: additionally opens the AP "logamatic-mqtt-<chipid>" (open network)
// with a captive DNS, used when no WiFi is configured or
// the configured network cannot be reached at boot.

void webconfigBegin(bool portalMode);
void webconfigLoop();
bool webconfigPortalActive();
