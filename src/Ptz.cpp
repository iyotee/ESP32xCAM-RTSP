#include "Ptz.h"

#include <Arduino.h>
#include <driver/ledc.h>
#include <math.h>

#include "Settings.h"
#include "config.h"

namespace ptz {
namespace {

constexpr ledc_timer_bit_t kDutyResolution = LEDC_TIMER_14_BIT;
// The camera XCLK owns LEDC_TIMER_0/LEDC_CHANNEL_0 on ESP32/S2; keep the
// servos on timer 1 and channels 1/2 so the two never fight over a timer.
constexpr ledc_timer_t kTimer = LEDC_TIMER_1;
constexpr ledc_channel_t kPanChannel = LEDC_CHANNEL_1;
constexpr ledc_channel_t kTiltChannel = LEDC_CHANNEL_2;
constexpr ledc_mode_t kMode = LEDC_LOW_SPEED_MODE;
constexpr uint32_t kServoRefreshMs = 20;  // 50 Hz servo frame period

bool gRunning = false;
bool gPanAttached = false;
bool gTiltAttached = false;
float gPanDegF = float(cfg::kServoHomeDeg);
float gTiltDegF = float(cfg::kServoHomeDeg);
int gHomePanDeg = cfg::kServoHomeDeg;
int gHomeTiltDeg = cfg::kServoHomeDeg;
uint32_t gLastPanDuty = UINT32_MAX;
uint32_t gLastTiltDuty = UINT32_MAX;
float gVelPan = 0.0f;   // ONVIF space -1..1
float gVelTilt = 0.0f;
uint32_t gLastPollMs = 0;
uint32_t gLastWriteMs = 0;

float clampDegF(float deg) { return deg < 0.0f ? 0.0f : (deg > 180.0f ? 180.0f : deg); }
int clampDeg(int deg) { return deg < 0 ? 0 : (deg > 180 ? 180 : deg); }

// Hobby servo pulse: ~500-2400 us maps to 0-180 deg.
uint32_t dutyForDegF(float deg) {
  const float pulseUs = float(cfg::kServoMinPulseUs) +
                        float(cfg::kServoMaxPulseUs - cfg::kServoMinPulseUs) * deg / 180.0f;
  return uint32_t(lroundf(pulseUs * float((1u << kDutyResolution) - 1u) / 20000.0f));
}

void writeServos(bool force = false) {
  if (gPanAttached) {
    const uint32_t d = dutyForDegF(gPanDegF);
    if (force || d != gLastPanDuty) {
      gLastPanDuty = d;
      ledc_set_duty(kMode, kPanChannel, d);
      ledc_update_duty(kMode, kPanChannel);
    }
  }
  if (gTiltAttached) {
    const uint32_t d = dutyForDegF(gTiltDegF);
    if (force || d != gLastTiltDuty) {
      gLastTiltDuty = d;
      ledc_set_duty(kMode, kTiltChannel, d);
      ledc_update_duty(kMode, kTiltChannel);
    }
  }
}

bool configureTimer() {
  ledc_timer_config_t timer = {};
  timer.speed_mode = kMode;
  timer.duty_resolution = kDutyResolution;
  timer.timer_num = kTimer;
  timer.freq_hz = 50;
  timer.clk_cfg = LEDC_AUTO_CLK;
  return ledc_timer_config(&timer) == ESP_OK;
}

bool attachChannel(int pin, ledc_channel_t channel) {
  ledc_channel_config_t ch = {};
  ch.gpio_num = pin;
  ch.speed_mode = kMode;
  ch.channel = channel;
  ch.intr_type = LEDC_INTR_DISABLE;
  ch.timer_sel = kTimer;
  ch.duty = 0;
  ch.hpoint = 0;
  ch.sleep_mode = LEDC_SLEEP_MODE_NO_ALIVE_NO_PD;
  return ledc_channel_config(&ch) == ESP_OK;
}

void attach() {
  const int panPin = settings::panPin();
  const int tiltPin = settings::tiltPin();
  if (panPin < 0 && tiltPin < 0) return;
  if (!configureTimer()) return;
  if (panPin >= 0) gPanAttached = attachChannel(panPin, kPanChannel);
  if (tiltPin >= 0) gTiltAttached = attachChannel(tiltPin, kTiltChannel);
}

void detach() {
  if (gPanAttached) {
    ledc_stop(kMode, kPanChannel, 0);
    gPanAttached = false;
  }
  if (gTiltAttached) {
    ledc_stop(kMode, kTiltChannel, 0);
    gTiltAttached = false;
  }
  gLastPanDuty = UINT32_MAX;
  gLastTiltDuty = UINT32_MAX;
}

}  // namespace

bool begin(bool settle) {
  if (gRunning) return true;
  attach();
  if (!gPanAttached && !gTiltAttached) return false;
  gVelPan = gVelTilt = 0.0f;
  gLastPollMs = millis();
  gLastWriteMs = gLastPollMs;
  home();
  if (settle) delay(300);  // let the servos reach home before streaming starts
  gRunning = true;
  return true;
}

void end() {
  detach();
  gRunning = false;
  gVelPan = gVelTilt = 0.0f;
}

bool running() { return gRunning; }
bool moving() { return gRunning && (gVelPan != 0.0f || gVelTilt != 0.0f); }

void setPan(int deg) {
  gPanDegF = float(clampDeg(deg));
  gVelPan = 0.0f;
  writeServos();
}

void setTilt(int deg) {
  gTiltDegF = float(clampDeg(deg));
  gVelTilt = 0.0f;
  writeServos();
}

void setPanTilt(int panDeg, int tiltDeg) {
  gPanDegF = float(clampDeg(panDeg));
  gTiltDegF = float(clampDeg(tiltDeg));
  gVelPan = gVelTilt = 0.0f;
  writeServos();
}

int pan() { return int(lroundf(gPanDegF)); }
int tilt() { return int(lroundf(gTiltDegF)); }

void home() {
  gPanDegF = float(gHomePanDeg);
  gTiltDegF = float(gHomeTiltDeg);
  gVelPan = gVelTilt = 0.0f;
  writeServos(true);
}

void setHome(int panDeg, int tiltDeg) {
  gHomePanDeg = clampDeg(panDeg);
  gHomeTiltDeg = clampDeg(tiltDeg);
}

int homePan() { return gHomePanDeg; }
int homeTilt() { return gHomeTiltDeg; }

void continuous(float panVel, float tiltVel) {
  gVelPan = panVel < -1.0f ? -1.0f : (panVel > 1.0f ? 1.0f : panVel);
  gVelTilt = tiltVel < -1.0f ? -1.0f : (tiltVel > 1.0f ? 1.0f : tiltVel);
  gLastPollMs = millis();
}

void stop() {
  gVelPan = 0.0f;
  gVelTilt = 0.0f;
}

void poll(uint32_t nowMs) {
  if (!gRunning) return;
  const uint32_t dt = nowMs - gLastPollMs;
  gLastPollMs = nowMs;
  if (gVelPan == 0.0f && gVelTilt == 0.0f) return;

  const float step = cfg::kPtzSpeedDegPerSec * float(dt) / 1000.0f;
  gPanDegF = clampDegF(gPanDegF + gVelPan * step);
  gTiltDegF = clampDegF(gTiltDegF + gVelTilt * step);

  if ((gVelPan > 0.0f && gPanDegF >= 180.0f) || (gVelPan < 0.0f && gPanDegF <= 0.0f)) gVelPan = 0.0f;
  if ((gVelTilt > 0.0f && gTiltDegF >= 180.0f) || (gVelTilt < 0.0f && gTiltDegF <= 0.0f)) gVelTilt = 0.0f;

  if (nowMs - gLastWriteMs >= kServoRefreshMs || (gVelPan == 0.0f && gVelTilt == 0.0f)) {
    gLastWriteMs = nowMs;
    writeServos();
  }
}

}  // namespace ptz
