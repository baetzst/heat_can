#pragma once

// Set by version.py from version.txt (and git). Fallbacks for other build setups.
#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif
#ifndef FW_GIT
#define FW_GIT ""
#endif

// GitHub repository checked for newer releases (done by the browser on the Firmware tab)
#ifndef FW_REPO
#define FW_REPO "baetzst/logamatic-mqtt"
#endif
