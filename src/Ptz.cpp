#include "Ptz.h"

#include <Arduino.h>
#include <driver/ledc.h>

#include "Settings.h"
#include "config.h"

namespace ptz {
namespace {

constexpr int kHomeDeg = cfg::kServoHomeDeg;
constexpr ledc_timer_bit_t kDutyResolution = LEDC_TIMER_14_BIT;
// The camera XCLK owns LEDC_TIMER_0/LEDC_CHANNEL_0 on ESP32/S2; keep the
// servos on timer 1 and channels 1/2 so the two never fight over a timer.
constexpr ledc_timer_t kTimer = LEDC_TIMER_1;
constexpr ledc_channel_t kPanChannel = LEDC_CHANNEL_1;
constexpr ledc_channel_t kTiltChannel = LEDC_CHANNEL_2;
constexpr ledc_mode_t kMode = LEDC_LOW_SPEED_MODE;

bool gRunning = false;
bool gPanAttached = false;
bool gTiltAttached = false;
int gPanDeg = kHomeDeg;
int gTiltDeg = kHomeDeg;
float gVelPan = 0.0f;   // ONVIF space -1..1
float gVelTilt = 0.0f;
uint32_t gLastPollMs = 0;

int clampDeg(int deg) { return deg < 0 ? 0 : (deg > 180 ? 180 : deg); }

// Hobby servo pulse: ~500-2400 us maps to 0-180 deg (adjust the config if
// your servos hit the mechanical stops earlier).
uint32_t dutyForDeg(int deg) {
  const float pulseUs = float(cfg::kServoMinPulseUs) +
                        float(cfg::kServoMaxPulseUs - cfg::kServoMinPulseUs) * deg / 180.0f;
  return uint32_t(pulseUs * ((1 << kDutyResolution) - 1) / 20000.0f);
}

void writeServos() {
  if (gPanAttached) {
    ledc_set_duty(kMode, kPanChannel, dutyForDeg(gPanDeg));
    ledc_update_duty(kMode, kPanChannel);
  }
  if (gTiltAttached) {
    ledc_set_duty(kMode, kTiltChannel, dutyForDeg(gTiltDeg));
    ledc_update_duty(kMode, kTiltChannel);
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
}

}  // namespace

bool begin(bool settle) {
  if (gRunning) return true;
  attach();
  if (!gPanAttached && !gTiltAttached) return false;
  gVelPan = gVelTilt = 0.0f;
  gLastPollMs = millis();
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

void setPan(int deg) {
  gPanDeg = clampDeg(deg);
  gVelPan = 0.0f;
  writeServos();
}

void setTilt(int deg) {
  gTiltDeg = clampDeg(deg);
  gVelTilt = 0.0f;
  writeServos();
}

int pan() { return gPanDeg; }
int tilt() { return gTiltDeg; }

void home() {
  gPanDeg = gTiltDeg = kHomeDeg;
  writeServos();
}

void continuous(float panVel, float tiltVel) {
  gVelPan = panVel;
  gVelTilt = tiltVel;
}

void poll(uint32_t nowMs) {
  if (!gRunning) return;
  const uint32_t dt = nowMs - gLastPollMs;
  gLastPollMs = nowMs;
  if (gVelPan == 0.0f && gVelTilt == 0.0f) return;
  const float step = cfg::kPtzSpeedDegPerSec * float(dt) / 1000.0f;
  gPanDeg = clampDeg(int(gPanDeg + gVelPan * step + (gVelPan > 0 ? 0.5f : -0.5f)));
  gTiltDeg = clampDeg(int(gTiltDeg + gVelTilt * step + (gVelTilt > 0 ? 0.5f : -0.5f)));
  // Arriving at a stop clamps the axis velocity too.
  if ((gVelPan > 0 && gPanDeg == 180) || (gVelPan < 0 && gPanDeg == 0)) gVelPan = 0;
  if ((gVelTilt > 0 && gTiltDeg == 180) || (gVelTilt < 0 && gTiltDeg == 0)) gVelTilt = 0;
  writeServos();
}

}  // namespace ptz
