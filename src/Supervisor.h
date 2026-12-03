// Last-resort recovery for a camera nobody can reach.
//
// A main loop that stops coming round trips the task watchdog, which reboots
// the board; a long WiFi outage restarts it (see WifiLink). Both kinds of
// restart are counted in NVS, so /status still shows them after a power cycle.
#pragma once

#include <stdint.h>

namespace supervisor {

// Counts the restart that led here when it was a watchdog or a crash.
void begin();
// Call at the end of setup(): from then on the loop must come round within
// cfg::kLoopWatchdogMs.
void watchLoop();
// Keeps the watchdog quiet during long synchronous work (firmware upload).
void feed();
// Counts the event and restarts the board. Does not return.
void restartForNoWifi();

uint32_t crashRestarts();  // watchdog or panic restarts since first install
uint32_t wifiRestarts();   // restarts after a long WiFi outage

#ifdef XCAM_TEST_HOOKS
// Bench builds only: provoke each failure. A timer restarts the board anyway if
// the protection under test does not.
void testHang();
void testDropWifi();
bool testWifiDropped();
#endif

}  // namespace supervisor
