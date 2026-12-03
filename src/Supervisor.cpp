#include "Supervisor.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <sdkconfig.h>
#ifdef XCAM_TEST_HOOKS
#include <WiFi.h>
#include <esp_timer.h>
#endif

#include "config.h"

namespace supervisor {
namespace {

// Own namespace: a factory reset of the settings must not erase the history.
constexpr const char *kStore = "health";
constexpr const char *kCrashKey = "crash";
constexpr const char *kWifiKey = "wifi";

uint32_t gCrashes = 0;
uint32_t gWifi = 0;

uint32_t bump(const char *key) {
  Preferences p;
  if (!p.begin(kStore, false)) return 0;
  const uint32_t value = p.getUInt(key, 0) + 1;
  p.putUInt(key, value);
  p.end();
  return value;
}

bool crashed(esp_reset_reason_t reason) {
  return reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
         reason == ESP_RST_WDT;
}

}  // namespace

void begin() {
  Preferences p;
  if (p.begin(kStore, false)) {
    gCrashes = p.getUInt(kCrashKey, 0);
    gWifi = p.getUInt(kWifiKey, 0);
    p.end();
  }
  if (crashed(esp_reset_reason())) {
    gCrashes = bump(kCrashKey);
    log_e("restarted by a watchdog or a crash (reason %d, %u so far)", int(esp_reset_reason()), unsigned(gCrashes));
  }
}

void watchLoop() {
  // The stock 5 s is too tight for a camera that stalls or a slow flash write.
  esp_task_wdt_config_t config = {};
  config.timeout_ms = cfg::kLoopWatchdogMs;
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
  config.idle_core_mask |= 1u << 0;
#endif
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
  config.idle_core_mask |= 1u << 1;
#endif
  config.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&config) != ESP_OK) log_e("cannot set the watchdog timeout");
  enableLoopWDT();
  log_i("loop watchdog armed (%u s)", unsigned(cfg::kLoopWatchdogMs / 1000));
}

void feed() { feedLoopWDT(); }

void restartForNoWifi() {
  bump(kWifiKey);
  ESP.restart();
}

uint32_t crashRestarts() { return gCrashes; }
uint32_t wifiRestarts() { return gWifi; }

#ifdef XCAM_TEST_HOOKS
namespace {

bool gWifiDropped = false;

void restartAfter(uint64_t us) {
  static esp_timer_handle_t timer = nullptr;
  const esp_timer_create_args_t args = {.callback = [](void *) { esp_restart(); },
                                        .arg = nullptr,
                                        .dispatch_method = ESP_TIMER_TASK,
                                        .name = "test-fallback",
                                        .skip_unhandled_events = false};
  if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_once(timer, us);
}

}  // namespace

void testHang() {
  log_w("TEST: freezing the main loop");
  restartAfter(40ull * 1000 * 1000);
  for (;;) {
  }
}

void testDropWifi() {
  log_w("TEST: leaving WiFi for good");
  restartAfter(8ull * 60 * 1000 * 1000);
  gWifiDropped = true;
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false);
}

bool testWifiDropped() { return gWifiDropped; }
#endif

}  // namespace supervisor
