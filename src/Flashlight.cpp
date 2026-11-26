#include "Flashlight.h"

#include <Arduino.h>

#include "config.h"

namespace flashlight {
namespace {

constexpr int kPin = cfg::kFlashPin;
bool gOn = false;

}  // namespace

void begin() {
  if (kPin < 0) return;
  pinMode(kPin, OUTPUT);
  digitalWrite(kPin, LOW);
  gOn = false;
}

bool running() { return kPin >= 0; }

void set(bool on) {
  if (kPin < 0) return;
  gOn = on;
  digitalWrite(kPin, on ? HIGH : LOW);
}

bool on() { return gOn; }

}  // namespace flashlight
