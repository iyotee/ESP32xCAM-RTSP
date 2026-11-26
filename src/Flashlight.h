// Board flashlight/indicator LED (pin from the selected board profile).
// Simple digital output: full on / full off. The pin is configurable in
// config.h (kFlashPin, -1 disables).
#pragma once

namespace flashlight {

// Configures the pin and forces the LED off. Always succeeds (no-op when
// kFlashPin < 0).
void begin();
bool running();
void set(bool on);
bool on();

}  // namespace flashlight
